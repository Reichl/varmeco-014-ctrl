#define _GNU_SOURCE
#include "hal_odroid.h"
#include "fws_control.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <gpiod.h>

/* Frischwasserpumpe darf tiefer takten: bei kleinen Zapfmengen sind 15 % viel zu viel */
#define SSR_FW_MIN_DUTY 0.05f

extern volatile int g_running;
extern SystemConfig g_cfg;

/* libgpiod v2 Handles und Pin-Offsets für die beiden I2C-Port-Expander (TCA6424) */
static struct gpiod_line_request *s_req_exp1 = NULL;
static struct gpiod_line_request *s_req_exp3 = NULL;
static unsigned int s_off_ssr[SSR_COUNT];
static unsigned int s_off_zr = 0, s_off_vent = 0;
static unsigned int s_off_sol_fg = 0, s_off_wq1_af = 0, s_off_wq2_af = 0;
static unsigned int s_off_hg1_up = 0, s_off_hg1_dn = 0, s_off_hg2_up = 0, s_off_hg2_dn = 0;

/* Aktuelle Soll-Tastverhältnisse (0.0 - 1.0) und I2C-Mutex für thread-sichere Buszugriffe */
static volatile float s_ssr_duty[SSR_COUNT] = {0};
static volatile float s_digital_outputs[OUT_COUNT] = {0};
static pthread_mutex_t s_i2c_mutex = PTHREAD_MUTEX_INITIALIZER;
static int s_input_fd = -1;

/* Verknüpfung der SSR-Ausgänge mit ihren Handbetrieb-Kanälen */
static const OutputChannel s_ssr_map[SSR_COUNT] = {
    OUT_PUMP_FW, OUT_SOL_KOL_P, OUT_SOL_HK_P, OUT_HG1_P, OUT_HG2_P,
    OUT_WQ1_P, OUT_WQ1_FG_V, OUT_WQ2_P, OUT_WQ2_FG_V, OUT_WQ2_RLA_P
};
static const bool s_ssr_is_pump[SSR_COUNT] = {
    true, true, true, true, true, true, false, true, false, true
};
static const SsrChannel s_output_ssr_map[OUT_COUNT] = {
    SSR_PUMP_FW, SSR_COUNT, SSR_SOL_KOL_P, SSR_SOL_HK_P, SSR_COUNT,
    SSR_HG1_P, SSR_COUNT, SSR_COUNT, SSR_HG2_P, SSR_COUNT, SSR_COUNT,
    SSR_WQ1_P, SSR_WQ1_FG_V, SSR_COUNT, SSR_COUNT,
    SSR_WQ2_P, SSR_WQ2_FG_V, SSR_WQ2_RLA_P,
    SSR_COUNT /* VENT_FW */
};

/* Überschreibt den Automatik-Ausgangswert, falls der Kanal auf Hand EIN/AUS steht */
static inline float apply_man_duty(OutputChannel ch, float auto_d) {
    if (ch >= OUT_COUNT || g_cfg.manual_mode[ch] == MAN_AUTO) return auto_d;
    return (g_cfg.manual_mode[ch] == MAN_ON) ? 1.0f : 0.0f;
}

/* Überschreibt den Automatik-Schaltzustand, falls der Kanal im Servicemenü auf Hand EIN/AUS steht */
static inline bool apply_man_bool(OutputChannel ch, bool auto_on) {
    if (ch >= OUT_COUNT || g_cfg.manual_mode[ch] == MAN_AUTO) return auto_on;
    return (g_cfg.manual_mode[ch] == MAN_ON);
}

/* Pumpe läuft, wenn ihr wirksames Tastverhältnis (Automatik oder Hand) über 1 % liegt */
static inline bool pump_running(SsrChannel ch) {
    return apply_man_duty(s_ssr_map[ch], s_ssr_duty[ch]) > 0.01f;
}

/* Wirksamer Ventilzustand: Bei laufender Pumpe immer EIN (hat Vorrang vor Hand AUS), sonst Automatik/Hand */
static bool valve_state(OutputChannel ch) {
    switch (ch) {
    case OUT_VENT_FW:
        return pump_running(SSR_PUMP_FW) || apply_man_bool(ch, false);
    case OUT_SOL_FG_V:
        return pump_running(SSR_SOL_KOL_P) || pump_running(SSR_SOL_HK_P) ||
               apply_man_bool(ch, s_digital_outputs[ch] > 0.5f);
    case OUT_WQ1_FG_V:
        return pump_running(SSR_WQ1_P) || apply_man_bool(ch, s_ssr_duty[SSR_WQ1_FG_V] > 0.01f);
    case OUT_WQ2_FG_V:
        return pump_running(SSR_WQ2_P) || pump_running(SSR_WQ2_RLA_P) ||
               apply_man_bool(ch, s_ssr_duty[SSR_WQ2_FG_V] > 0.01f);
    default:
        return false;
    }
}

/* Setzt einen einzelnen Ausgangs-Pin auf Expander 1 (geschützt durch I2C-Mutex) */
static void set_exp1(unsigned int off, bool on) {
    if (!s_req_exp1) return;
    pthread_mutex_lock(&s_i2c_mutex);
    gpiod_line_request_set_value(s_req_exp1, off, on ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
    pthread_mutex_unlock(&s_i2c_mutex);
}

/* Setzt einen einzelnen Ausgangs-Pin auf Expander 3 (geschützt durch I2C-Mutex) */
static void set_exp3(unsigned int off, bool on) {
    if (!s_req_exp3) return;
    pthread_mutex_lock(&s_i2c_mutex);
    gpiod_line_request_set_value(s_req_exp3, off, on ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
    pthread_mutex_unlock(&s_i2c_mutex);
}

/* Hardware-Schnittstellen für Pumpen, Ventile, Heizkreismischer und Wärmequellen */
void hal_set_ssr_duty(SsrChannel ch, float duty) { if (ch < SSR_COUNT) s_ssr_duty[ch] = duty; }
float hal_get_output_value(uint8_t output_id) {
    if (output_id >= OUT_COUNT) return -1.0f;
    if (output_id == OUT_VENT_FW || output_id == OUT_SOL_FG_V || output_id == OUT_WQ1_FG_V || output_id == OUT_WQ2_FG_V)
        return valve_state((OutputChannel)output_id) ? 1.0f : 0.0f;

    SsrChannel ch = s_output_ssr_map[output_id];
    if (ch == SSR_COUNT) {
        bool on = apply_man_bool((OutputChannel)output_id, s_digital_outputs[output_id] > 0.5f);
        if (output_id == OUT_HG1_MI_UP || output_id == OUT_HG1_MI_DN ||
            output_id == OUT_HG2_MI_UP || output_id == OUT_HG2_MI_DN) {
            uint8_t other_id = output_id == OUT_HG1_MI_UP ? OUT_HG1_MI_DN :
                               output_id == OUT_HG1_MI_DN ? OUT_HG1_MI_UP :
                               output_id == OUT_HG2_MI_UP ? OUT_HG2_MI_DN : OUT_HG2_MI_UP;
            bool other_on = apply_man_bool((OutputChannel)other_id, s_digital_outputs[other_id] > 0.5f);
            if (on && other_on) on = false;
        }
        return on ? 1.0f : 0.0f;
    }

    float value = apply_man_duty((OutputChannel)output_id, s_ssr_duty[ch]);
    if (s_ssr_is_pump[ch]) {
        float min_duty = (ch == SSR_PUMP_FW) ? SSR_FW_MIN_DUTY : 0.15f;
        if (value > 0.01f && value < min_duty) value = min_duty;
        return value;
    }
    return apply_man_bool((OutputChannel)output_id, value > 0.01f) ? 1.0f : 0.0f;
}

void hw_set_pump_zr(bool on) {
    s_digital_outputs[OUT_PUMP_ZR] = on;
}
void hw_set_sol_kol_pwm(float d) { hal_set_ssr_duty(SSR_SOL_KOL_P, d); }
void hw_set_sol_hk_pwm(float d)  { hal_set_ssr_duty(SSR_SOL_HK_P, d); }
/* Merkt nur die Anforderung; geschaltet wird im ssr_pwm_thread zusammen mit der Pumpenkopplung */
void hw_set_sol_fg_valve(bool on) {
    s_digital_outputs[OUT_SOL_FG_V] = on;
}
void hw_set_hg_pump_pwm(int id, float d) { hal_set_ssr_duty(id == 1 ? SSR_HG1_P : SSR_HG2_P, d); }

/* Steuert den 3-Punkt-Mischer (dir: >0 AUF, <0 ZU, 0 STOP) mit gegenseitiger Hardware-Verriegelung */
void hw_set_hg_mixer(int id, int dir) {
    OutputChannel ch_up = (id == 1) ? OUT_HG1_MI_UP : OUT_HG2_MI_UP;
    OutputChannel ch_dn = (id == 1) ? OUT_HG1_MI_DN : OUT_HG2_MI_DN;
    bool u = apply_man_bool(ch_up, dir > 0);
    bool d = apply_man_bool(ch_dn, dir < 0);
    if (u && d) { u = false; d = false; } // Verriegelung: niemals UP und DN gleichzeitig
    set_exp3((id == 1) ? s_off_hg1_up : s_off_hg2_up, u);
    set_exp3((id == 1) ? s_off_hg1_dn : s_off_hg2_dn, d);
    s_digital_outputs[ch_up] = dir > 0;
    s_digital_outputs[ch_dn] = dir < 0;
}

void hw_set_wq1_outputs(float rla, float p, bool fg, bool af) {
    (void)rla;
    hal_set_ssr_duty(SSR_WQ1_P, p);
    hal_set_ssr_duty(SSR_WQ1_FG_V, fg ? 1.0f : 0.0f);
    bool state = apply_man_bool(OUT_WQ1_AF, af);
    set_exp3(s_off_wq1_af, state);
    s_digital_outputs[OUT_WQ1_AF] = af;
}
void hw_set_wq2_outputs(float rla, float p, bool fg, bool af) {
    hal_set_ssr_duty(SSR_WQ2_RLA_P, rla); hal_set_ssr_duty(SSR_WQ2_P, p); hal_set_ssr_duty(SSR_WQ2_FG_V, fg ? 1.0f : 0.0f);
    bool state = apply_man_bool(OUT_WQ2_AF, af);
    set_exp3(s_off_wq2_af, state);
    s_digital_outputs[OUT_WQ2_AF] = af;
}

/* Konfiguriert eine Gruppe von GPIO-Pins als Active-Low-Ausgänge (passend für Optokoppler/SSR-Stufen) */
static struct gpiod_line_request* req_lines(struct gpiod_chip *chip, unsigned int *offs, int cnt) {
    struct gpiod_line_settings *st = gpiod_line_settings_new();
    gpiod_line_settings_set_direction(st, GPIOD_LINE_DIRECTION_OUTPUT);
    gpiod_line_settings_set_active_low(st, true);
    gpiod_line_settings_set_output_value(st, GPIOD_LINE_VALUE_INACTIVE);
    struct gpiod_line_config *lc = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lc, offs, cnt, st);
    struct gpiod_request_config *rc = gpiod_request_config_new();
    gpiod_request_config_set_consumer(rc, CONSUMER_NAME);
    struct gpiod_line_request *req = gpiod_chip_request_lines(chip, rc, lc);
    gpiod_request_config_free(rc); gpiod_line_config_free(lc); gpiod_line_settings_free(st);
    return req;
}

/* Scannt /dev/gpiochip* nach den Device-Tree-Pin-Namen und öffnet das Linux gpio-keys Input-Device */
bool hal_init_gpio(void) {
    DIR *dir = opendir("/dev");
    if (!dir) return false;
    struct dirent *e; char path[512];
    while ((e = readdir(dir)) != NULL) {
        if (strncmp(e->d_name, "gpiochip", 8) != 0) continue;
        snprintf(path, sizeof(path), "/dev/%s", e->d_name);
        struct gpiod_chip *chip = gpiod_chip_open(path);
        if (!chip) continue;
        int fw = gpiod_chip_get_line_offset_from_name(chip, LINE_PUMP_FW);
        if (fw >= 0) {
            s_off_ssr[0]=fw; s_off_ssr[1]=gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_KOL_P);
            s_off_ssr[2]=gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_HK_P); s_off_ssr[3]=gpiod_chip_get_line_offset_from_name(chip, LINE_HG1_P);
            s_off_ssr[4]=gpiod_chip_get_line_offset_from_name(chip, LINE_HG2_P); s_off_ssr[5]=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ1_P);
            s_off_ssr[6]=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ1_FG_V); s_off_ssr[7]=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_P);
            s_off_ssr[8]=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_FG_V); s_off_ssr[9]=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_RLA_P);
            s_off_zr=gpiod_chip_get_line_offset_from_name(chip, LINE_PUMP_ZR); s_off_vent=gpiod_chip_get_line_offset_from_name(chip, LINE_VENT_FW);
            unsigned int offs[12] = {s_off_ssr[0],s_off_ssr[1],s_off_ssr[2],s_off_ssr[3],s_off_ssr[4],s_off_ssr[5],s_off_ssr[6],s_off_ssr[7],s_off_ssr[8],s_off_ssr[9],s_off_zr,s_off_vent};
            s_req_exp1 = req_lines(chip, offs, 12);
        } else if (gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_FG_V) >= 0) {
            s_off_sol_fg=gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_FG_V); s_off_wq1_af=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ1_AF);
            s_off_wq2_af=gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_AF); s_off_hg1_dn=gpiod_chip_get_line_offset_from_name(chip, LINE_HG1_MI_DN);
            s_off_hg1_up=gpiod_chip_get_line_offset_from_name(chip, LINE_HG1_MI_UP); s_off_hg2_dn=gpiod_chip_get_line_offset_from_name(chip, LINE_HG2_MI_DN);
            s_off_hg2_up=gpiod_chip_get_line_offset_from_name(chip, LINE_HG2_MI_UP);
            unsigned int offs[7] = {s_off_sol_fg,s_off_wq1_af,s_off_wq2_af,s_off_hg1_dn,s_off_hg1_up,s_off_hg2_dn,s_off_hg2_up};
            s_req_exp3 = req_lines(chip, offs, 7);
        }
        gpiod_chip_close(chip);
    }
    closedir(dir);

    dir = opendir("/dev/input");
    if (dir) {
        char name[128];
        while ((e = readdir(dir)) != NULL) {
            if (strncmp(e->d_name, "event", 5) != 0) continue;
            snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
            int fd = open(path, O_RDONLY | O_NONBLOCK);
            if (fd >= 0 && ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 && strstr(name, "gpio-keys")) { s_input_fd = fd; break; }
            if (fd >= 0) close(fd);
        }
        closedir(dir);
    }
    return (s_req_exp1 && s_req_exp3);
}

/* Liest nicht-blockierend alle gedrückten oder gehaltenen Tasten aus /dev/input/eventX aus */
uint8_t hw_read_keys(void) {
    if (s_input_fd < 0) return 0;
    struct input_event ev; uint8_t m = 0;
    while (read(s_input_fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type == EV_KEY && (ev.value == 1 || ev.value == 2)) {
            if (ev.code == KEY_ESC) m |= BTN_ESC; else if (ev.code == KEY_ENTER) m |= BTN_ENTER;
            else if (ev.code == KEY_UP) m |= BTN_UP; else if (ev.code == KEY_DOWN) m |= BTN_DOWN;
        }
    }
    return m;
}

/* Wellenpaketsteuerung für Pumpen; Ventile werden je 20-ms-Schritt nur EIN oder AUS geschaltet.
 * Ventile bleiben während der Pulspausen der Pumpen durchgehend EIN. */
void* ssr_pwm_thread(void* arg) {
    (void)arg;
    enum gpiod_line_value last_vals[SSR_COUNT];
    for (int i = 0; i < SSR_COUNT; i++) last_vals[i] = GPIOD_LINE_VALUE_INACTIVE;
    bool last_fw_vent = false, last_sol_vent = false, last_zr = false;
    float fw_acc = 1.0f; /* Impulsverteilung der Frischwasserpumpe; 1.0 = erster Schritt sofort EIN */

    while (g_running) {
        for (int w = 0; w < 50 && g_running; w++) {
            float thr = (float)w / 50.0f;
            enum gpiod_line_value new_vals[SSR_COUNT];
            bool changed = false;

            for (int ch = 0; ch < SSR_COUNT; ch++) {
                float d = apply_man_duty(s_ssr_map[ch], s_ssr_duty[ch]);
                bool on;
                if (s_ssr_is_pump[ch]) {
                    float min_duty = (ch == SSR_PUMP_FW) ? SSR_FW_MIN_DUTY : 0.15f;
                    if (d > 0.01f && d < min_duty) d = min_duty; /* Mindestleistung gegen Festlaufen */
                    if (ch == SSR_PUMP_FW) {
                        /* Gleichmäßig verteilte 20-ms-Impulse statt eines Blocks je Sekunde: neue Werte wirken sofort */
                        on = false;
                        if (d > 0.01f) {
                            fw_acc += d;
                            if (fw_acc >= 1.0f) { fw_acc -= 1.0f; on = true; }
                        } else {
                            fw_acc = 1.0f;
                        }
                    } else {
                        on = d > 0.01f && thr < d;
                    }
                } else {
                    on = valve_state(s_ssr_map[ch]);
                }
                new_vals[ch] = on ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE;
                if (new_vals[ch] != last_vals[ch]) changed = true;
            }

            /* Ventile FW und SOL (keine SSR-Kanäle) vor den Pumpen schalten */
            bool fw_vent = valve_state(OUT_VENT_FW);
            if (fw_vent != last_fw_vent) { set_exp1(s_off_vent, fw_vent); last_fw_vent = fw_vent; }
            bool sol_vent = valve_state(OUT_SOL_FG_V);
            if (sol_vent != last_sol_vent) { set_exp3(s_off_sol_fg, sol_vent); last_sol_vent = sol_vent; }
            bool zr = apply_man_bool(OUT_PUMP_ZR, s_digital_outputs[OUT_PUMP_ZR] > 0.5f);
            if (zr != last_zr) { set_exp1(s_off_zr, zr); last_zr = zr; }

            // Nur auf den I2C-Bus schreiben, wenn sich mindestens 1 Ausgang geaendert hat!
            if (changed && s_req_exp1) {
                pthread_mutex_lock(&s_i2c_mutex);
                gpiod_line_request_set_values_subset(s_req_exp1, SSR_COUNT, s_off_ssr, new_vals);
                pthread_mutex_unlock(&s_i2c_mutex);
                memcpy(last_vals, new_vals, sizeof(new_vals));
            }
            usleep(20000);
        }
    }
    /* Sicherheitsabschaltung: beim Beenden des Threads alle SSR-Ausgänge deaktivieren */
    for (int ch = 0; ch < SSR_COUNT; ch++) last_vals[ch] = GPIOD_LINE_VALUE_INACTIVE;
    if (s_req_exp1) {
        pthread_mutex_lock(&s_i2c_mutex);
        gpiod_line_request_set_values_subset(s_req_exp1, SSR_COUNT, s_off_ssr, last_vals);
        pthread_mutex_unlock(&s_i2c_mutex);
    }
    set_exp1(s_off_vent, false);
    set_exp1(s_off_zr, false);
    set_exp3(s_off_sol_fg, false);
    return NULL;
}

/* Gibt beim Programmende alle libgpiod-Handles und das Input-Device sauber frei */
void hal_cleanup_gpio(void) {
    /* Mischer und Kesselanforderungen vor der Freigabe abschalten, sonst können die Leitungen aktiv bleiben */
    set_exp3(s_off_hg1_up, false);
    set_exp3(s_off_hg1_dn, false);
    set_exp3(s_off_hg2_up, false);
    set_exp3(s_off_hg2_dn, false);
    set_exp3(s_off_wq1_af, false);
    set_exp3(s_off_wq2_af, false);
    if (s_req_exp1) { gpiod_line_request_release(s_req_exp1); s_req_exp1 = NULL; }
    if (s_req_exp3) { gpiod_line_request_release(s_req_exp3); s_req_exp3 = NULL; }
    if (s_input_fd >= 0) { close(s_input_fd); s_input_fd = -1; }
}
