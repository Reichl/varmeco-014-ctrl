#define _GNU_SOURCE
#include "hal_odroid.h"
#include "fws_control.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"
#include "config.h"
#include "sensor_limits.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <linux/pps.h>

extern SystemConfig g_cfg;
extern volatile int g_running;
extern volatile float g_flow_l_min;
extern volatile uint64_t g_last_pps_ns;

bool hal_init_gpio(void);
void hal_cleanup_gpio(void);

static int   s_tz_fds[SENS_COUNT];
static float s_temps[SENS_COUNT];
static bool  s_temp_valid[SENS_COUNT];

/* Zuordnung der Sensor-IDs (0..17) zu den Kernel-Thermal-Zone-Namen im Device Tree */
static const char* s_tz_names[SENS_COUNT] = {
    TZ_FWE_EIN, TZ_FWE_AUS, TZ_FWE_ZIRK,
    TZ_WQ1_VL, TZ_WQ1_RL, TZ_WQ2_VL, TZ_WQ2_RL,
    TZ_HG1_VL, TZ_HG1_RL, TZ_HG2_VL, TZ_HG2_RL,
    TZ_AUSSEN, TZ_SOL_KOLL, TZ_SOL_VL,
    TZ_SP_KO, "T-SP-KU", TZ_SP_R1, TZ_SP_R2
};

/* Liefert einen monoton steigenden Zeitstempel in Nanosekunden (unempfindlich gegenüber NTP-Uhrzeitsprüngen) */
uint64_t get_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

/* Durchsucht /sys/class/thermal nach dem gewünschten Sensornamen und öffnet dessen temp-Datei */
static int open_tz(const char *name) {
    DIR *dir = opendir("/sys/class/thermal");
    if (!dir) return -1;
    struct dirent *e;
    char path[512], buf[64];
    int fd = -1;
    while ((e = readdir(dir)) != NULL) {
        if (strncmp(e->d_name, "thermal_zone", 12) != 0) continue;
        snprintf(path, sizeof(path), "/sys/class/thermal/%s/type", e->d_name);
        FILE *fp = fopen(path, "r");
        if (!fp) continue;
        if (fgets(buf, sizeof(buf), fp)) {
            buf[strcspn(buf, "\r\n")] = '\0';
            if (strcmp(buf, name) == 0) {
                fclose(fp);
                snprintf(path, sizeof(path), "/sys/class/thermal/%s/temp", e->d_name);
                fd = open(path, O_RDONLY);
                break;
            }
        }
        fclose(fp);
    }
    closedir(dir);
    return fd;
}

/* Liest einen Sensorwert (Milligrad) per pread, addiert den Fühler-Offset und glättet per Tiefpass (alpha) */
static void read_sensor_idx(int idx, float alpha) {
    if (s_tz_fds[idx] < 0) {
        s_temp_valid[idx] = false;
        return;
    }
    char buf[32];
    ssize_t len = pread(s_tz_fds[idx], buf, sizeof(buf) - 1, 0);
    if (len <= 0) {
        /* Lesefehler: keinen veralteten Messwert als gültig weiterverwenden */
        s_temp_valid[idx] = false;
        return;
    }
    if (len > 0) {
        buf[len] = '\0';

        float raw = atof(buf) / 1000.0f;
        if (!sensor_temp_ok(raw)) {
            /* Fühlerfehler: Rohwert ungefiltert und ohne Korrektur übernehmen, damit er außerhalb der Grenzen bleibt */
            s_temps[idx] = raw;
            s_temp_valid[idx] = false;
            return;
        }
        float val = raw + g_cfg.sensor_corr[idx]; // Korrekturwert (z.B. TF01 = -1.5K)
        if (!sensor_temp_ok(s_temps[idx])) alpha = 1.0f; // nach einem Fehler nicht vom Fehlerwert aus filtern
        s_temps[idx] = (1.0f - alpha) * s_temps[idx] + alpha * val;
        s_temp_valid[idx] = true;
    }
}

/* Initialisiert GPIOs und öffnet alle 18 Temperatursensoren mit ungefiltertem Erstmesswert */
bool hal_init_all(void) {
    if (!hal_init_gpio()) return false;
    for (int i = 0; i < SENS_COUNT; i++) {
        s_tz_fds[i] = open_tz(s_tz_names[i]);
        s_temps[i] = 25.0f;
        read_sensor_idx(i, 1.0f); // Initialwert ungefiltert übernehmen
    }
    return true;
}

/* Schließt alle offenen Thermal-Zone-Dateideskriptoren und gibt die GPIOs frei */
void hal_cleanup_all(void) {
    hal_cleanup_gpio();
    for (int i = 0; i < SENS_COUNT; i++) {
        if (s_tz_fds[i] >= 0) close(s_tz_fds[i]);
    }
}

/* Aktualisiert die 3 schnellen Frischwasser-Fühler (starke Rauschfilterung mit alpha = 0.2) */
void hal_update_fast_sensors(void) {
    for (int i = SENS_FWE_EIN; i <= SENS_FWE_ZIRK; i++) read_sensor_idx(i, 0.2f);
}

/* Aktualisiert alle übrigen Anlagenfühler (Speicher, Heizkreise, Solar, Kessel) im 1-Sekunden-Takt */
void hal_update_slow_sensors(void) {
    for (int i = SENS_WQ1_VL; i < SENS_COUNT; i++) read_sensor_idx(i, 0.4f);
}

/* Gibt die zuletzt gefilterte Temperatur in °C zurück (-127.0 °C bei ungültiger Sensor-ID) */
float hal_get_temp(SensorId id) {
    return (id < SENS_COUNT) ? s_temps[id] : -127.0f;
}

/* Meldet, ob der zuletzt gelesene Messwert gültig ist (kein Kabelbruch/Kurzschluss) */
bool hal_get_temp_valid(SensorId id) {
    return (id < SENS_COUNT) && s_temp_valid[id];
}

/* Hintergrund-Thread zur Volumenstrommessung (L/min) aus Zeitabständen der /dev/pps0-Impulse */
void* pps_flow_thread(void* arg) {
    (void)arg;
    int fd = open(PPS_DEVICE_PATH, O_RDWR);
    if (fd < 0) {
        /* Ohne Durchflussmessung wird keine Zapfung erkannt: melden und weiter versuchen */
        perror("[FEHLER] Durchflussmesser " PPS_DEVICE_PATH);
        while (fd < 0 && g_running) {
            sleep(5);
            fd = open(PPS_DEVICE_PATH, O_RDWR);
        }
        if (fd < 0) return NULL;
        fprintf(stderr, "[SYSTEM] Durchflussmesser wieder verfügbar\n");
    }
    struct pps_fdata fdata;
    memset(&fdata, 0, sizeof(fdata));
    fdata.timeout.sec = 1;
    uint64_t prev_ns = 0;

    while (g_running) {
        if (ioctl(fd, PPS_FETCH, &fdata) == 0) {
            uint64_t a_ns = (uint64_t)fdata.info.assert_tu.sec * 1000000000ULL + fdata.info.assert_tu.nsec;
            if (a_ns != prev_ns && prev_ns != 0 && (a_ns - prev_ns) > 100000) {
                float l_min = ((1e9f / (float)(a_ns - prev_ns)) / PPS_IMPULSES_PER_LITER) * 60.0f;
                g_flow_l_min = 0.7f * g_flow_l_min + 0.3f * l_min;
            }
            prev_ns = a_ns;
            g_last_pps_ns = get_time_ns();
        } else {
            g_flow_l_min = 0.0f;
            prev_ns = 0;
        }
    }
    close(fd);
    return NULL;
}
