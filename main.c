#define _GNU_SOURCE
#include "fws_control.h"
#include "sensor_limits.h"
#include "hal_odroid.h"
#include "web_telemetry.h"
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <math.h>
#include <signal.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>

/* Zeitbasis der Hauptschleife (10 ms) sowie Teiler für 20-ms-, 50-ms- und 1-s-Aufgaben */
#define LOOP_PERIOD_US       10000U
#define TICKS_20MS           2
#define TICKS_50MS           5
#define TICKS_1S             100
#define PPS_TIMEOUT_NS       1000000000ULL

/* Globale Laufzeitvariablen für Signalabbruch, Durchfluss-Thread und Anlagenkonfiguration */
volatile sig_atomic_t g_running = 1;
volatile float g_flow_l_min = 0.0f;
volatile uint64_t g_last_pps_ns = 0;
SystemConfig g_cfg;

/* Signal-Handler für sauberes Herunterfahren bei SIGINT (Strg+C) oder SIGTERM (systemd stop) */
void handle_signal(int sig) { (void)sig; g_running = 0; }

/* Fühlerwert für die Regler: ungültige Messwerte (nicht gefunden, Lesefehler, Kurzschluss) wie ein Kabelbruch melden */
static float regel_temp(SensorId id) {
    return hal_get_temp_valid(id) ? hal_get_temp(id) : SENSOR_OPEN_C + 1.0f;
}

/* Lebenszeichen an den systemd-Watchdog (WatchdogSec), ohne libsystemd; außerhalb von systemd ohne Wirkung */
static void watchdog_ping(void) {
    const char *path = getenv("NOTIFY_SOCKET");
    if (!path || (path[0] != '/' && path[0] != '@')) return;
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    size_t len = strlen(path);
    if (len >= sizeof(addr.sun_path)) return;
    memcpy(addr.sun_path, path, len);
    if (path[0] == '@') addr.sun_path[0] = '\0'; /* abstrakter Socket */
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    static const char msg[] = "WATCHDOG=1";
    sendto(fd, msg, sizeof(msg) - 1, MSG_NOSIGNAL | MSG_DONTWAIT,
           (const struct sockaddr *)&addr, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len));
    close(fd);
}

int main(void) {
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    printf("=== Varmeco/Sandler SYSTEM 014-2 (Odroid-U3) ===\n");

    /* 1. Konfiguration, Hardware-Abstraktion (GPIOs & Sensoren), Telemetrie und LCD initialisieren */
    config_load(&g_cfg);

    if (!hal_init_all()) {
	fprintf(stderr, "[FEHLER] Hardware-Init!\n");
	return 1;
    }

    telemetry_init();

    LcdDisplay lcd;
    lcd_init(&lcd);
    
    /* 2. Neuronales Netz (ggf. aus Flash-Datei) sowie alle Regler-Module initialisieren */
    NeuralNet nn; uint32_t train_steps = 0;
    if (!nn_load_weights(&nn, &train_steps)) nn_init(&nn);

    HistoryStep hist[DEADTIME_STEPS]; memset(hist, 0, sizeof(hist)); int h_idx = 0;
    ZirkController zirk; zirk_init(&zirk);
    SolarController solar; solar_init(&solar);
    HeatingCircuit hg1, hg2; heating_init(&hg1, 1); heating_init(&hg2, 2);
    HeatSourceController wq; wq_init(&wq);

    /* 3. Echtzeit-Hintergrund-Threads für SSR-Wellenpaket-PWM und PPS-Durchflussmessung starten */
    pthread_t t_ssr, t_pps;
    pthread_create(&t_ssr, NULL, ssr_pwm_thread, NULL);
    pthread_create(&t_pps, NULL, pps_flow_thread, NULL);

    float t_soll = config_get_active_fwe_soll(&g_cfg);
    float t_aus_prev = hal_get_temp(SENS_FWE_AUS), fws_pwm = 0.0f;
    int tick_20ms = 0, tick_50ms = 0, tick_1s = 0;
    bool was_tap = false, learned = false;
    /* Zustand des schnellen Frischwasser-Reglers */
    int tick_ctrl = 0;
    bool tapping = false;
    float dt_aus = 0.0f, nn_corr = 0.0f, nn_in[INPUT_NODES] = {0};
    float fws_i = 0.0f;               /* aufsummierter Anteil der Rückführung während einer Zapfung */
    uint64_t last_ctrl_ns = get_time_ns();

    /* 4. Hauptregelschleife im 10-ms-Raster */
    while (g_running) {
	/* Schnelle FWS-Sensoren bei Zapfung/Zirkulation alle 20 ms, im Ruhezustand alle 100 ms lesen */
	int fast_interval = (g_flow_l_min > FWS_MIN_FLOW_L_MIN || zirk.state == ZIRK_RUNNING) ? 2 : 10;
    	if (++tick_20ms >= fast_interval) {
        tick_20ms = 0;
        hal_update_fast_sensors();
    	}

        /* Komfort-Zirkulations-Zustandsmaschine (Kurzzapferkennung) im 10-ms-Takt ausführen */
        bool zirk_on = zirk_update_10ms(&zirk, &g_cfg, g_flow_l_min,
            hal_get_temp(SENS_SP_KU), hal_get_temp_valid(SENS_SP_KU),
            hal_get_temp(SENS_FWE_ZIRK), hal_get_temp_valid(SENS_FWE_ZIRK), t_soll);

        /* Alle 50 ms: Bedientasten abfragen und bei Eingabe das LCD sofort aktualisieren */
        if (++tick_50ms >= TICKS_50MS) {
            tick_50ms = 0;
            if (lcd_handle_keys(&lcd, hw_read_keys(), &g_cfg)) {
                t_soll = config_get_active_fwe_soll(&g_cfg);
                lcd_update_system(&lcd, &g_cfg, t_soll, hal_get_temp(SENS_FWE_EIN), hal_get_temp(SENS_FWE_AUS),
                    hal_get_temp(SENS_FWE_ZIRK), g_flow_l_min, fws_pwm, zirk_on, train_steps,
                    &solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_R2),
                    &hg1, &hg2, hal_get_temp(SENS_AUSSEN), &wq, hal_get_temp(SENS_WQ1_VL));
            }
        }

        /* Frischwasser-Regler alle 20 ms; im Sekundentakt zusätzlich vor dem Lernschritt mit neuer Änderungsrate */
        bool second_due = (tick_1s + 1 >= TICKS_1S);
        if (second_due) {
            float t_now = hal_get_temp(SENS_FWE_AUS);
            dt_aus = t_now - t_aus_prev; t_aus_prev = t_now; /* Änderung je Sekunde, Eingang des Netzes */
        }
        if (++tick_ctrl >= TICKS_20MS || second_due) {
            tick_ctrl = 0;

            /* Durchfluss auf 0 setzen, falls seit über 1 Sekunde kein Wasserzähler-Impuls einging */
            uint64_t last_pps = g_last_pps_ns; /* zuerst lesen, sonst kann die Differenz negativ werden */
            if (get_time_ns() - last_pps > PPS_TIMEOUT_NS) g_flow_l_min = 0.0f;

            float flow = g_flow_l_min, t_ein = hal_get_temp(SENS_FWE_EIN), t_aus = hal_get_temp(SENS_FWE_AUS);
            tapping = false;
            nn_corr = 0.0f;
            uint64_t now_ns = get_time_ns();
            float ctrl_dt = fminf((float)(now_ns - last_ctrl_ns) / 1e9f, 0.1f);
            last_ctrl_ns = now_ns;

            /* Verbrühschutz bei Überschreiten der Maximaltemperatur */
            if (!hal_get_temp_valid(SENS_FWE_EIN) || !hal_get_temp_valid(SENS_FWE_AUS) ||
                !sensor_temp_ok(t_ein) || !sensor_temp_ok(t_aus)) {
                /* Fühlerfehler oder Lesefehler: ohne gültige Ein-/Austrittstemperatur keine Regelung (Verbrühschutz) */
                fws_pwm = 0.0f;
                for (int i = 0; i < DEADTIME_STEPS; i++) hist[i].valid = false;
            }
            else if (t_aus >= g_cfg.fwe_max_temp) {
                fws_pwm = 0.0f;
                for (int i = 0; i < DEADTIME_STEPS; i++) hist[i].valid = false;
            }
            else if (flow < FWS_MIN_FLOW_L_MIN && !zirk_on) {
                /* Ruhezustand ohne Zapfung: Pumpe aus, Totzeit-Historie löschen, gelernte NN-Gewichte sichern */
                fws_pwm = 0.0f;
                for (int i = 0; i < DEADTIME_STEPS; i++) hist[i].valid = false;
                if (was_tap && learned) { nn_save_weights(&nn, train_steps); learned = false; }
                was_tap = false;
            } else if (flow < FWS_MIN_FLOW_L_MIN && zirk_on) {
                /* Reine Zirkulations-Nachheizung mit sanfter P-Regelung */
                for (int i = 0; i < DEADTIME_STEPS; i++) hist[i].valid = false; /* sonst lernt die nächste Zapfung mit alten Werten */
                fws_pwm = (t_aus < t_soll) ? fminf(fmaxf(FWS_ZIRK_PWM_MIN + (t_soll - t_aus) * FWS_ZIRK_P_GAIN, FWS_ZIRK_PWM_MIN), FWS_ZIRK_PWM_MAX) : 0.0f;
            } else {
                /* Aktive Warmwasserzapfung: physikalische Vorsteuerung + neuronale Netz-Korrektur */
                was_tap = true;
                tapping = true;
                float in[INPUT_NODES] = {
                    t_soll / NN_NORM_TEMP_DIV, t_aus / NN_NORM_TEMP_DIV, (t_soll - t_aus) / NN_NORM_ERR_DIV,
                    t_ein / NN_NORM_TEMP_DIV, flow / NN_NORM_FLOW_DIV, dt_aus / NN_NORM_DT_DIV
                };
                memcpy(nn_in, in, sizeof(in));
                float nn_out = nn_forward(&nn, nn_in);
                nn_corr = nn_out - NN_OUT_NEUTRAL;
                float delta_puf = fmaxf(t_ein - FWS_PUFFER_MIN_BASE_C, FWS_PUFFER_MIN_DELTA_K);
                float ff = (flow * (t_soll - FWS_COLD_WATER_EST_C)) / (FWS_FF_SCALE_FACTOR * delta_puf);
                /* Rückführung: zu kaltes Wasser erhöht die Pumpenleistung, auch wenn das Netz nicht lernt */
                /* Regelziel nie höher als erreichbar, sonst läuft die Pumpe auf 100 % und durchmischt den Puffer */
                float err = fminf(t_soll, t_ein - FWS_WT_APPROACH_K) - t_aus;
                /* Bei kleinem Durchfluss kommt die Antwort später am Fühler an: entsprechend sanfter regeln */
                float buf_gain = fminf(FWS_PI_REF_DELTA_K / delta_puf, 1.0f);
                float gain = buf_gain * fminf(fmaxf(flow / FWS_GAIN_REF_FLOW, FWS_GAIN_MIN), 1.0f);
                /* Aufsummieren: beim Aufheizen abwarten, solange die Temperatur schon steigt; zu heiß rasch abbauen */
                float gain_i = (err < 0.0f) ? buf_gain : (dt_aus > FWS_RISE_HOLD_K_S ? 0.0f : gain);
                float out = ff + nn_corr + gain * FWS_KP * err + fws_i;
                if ((out < 1.0f || err < 0.0f) && (out > 0.0f || err > 0.0f)) /* am Anschlag nicht weiter aufsummieren */
                    fws_i = fminf(fmaxf(fws_i + gain_i * FWS_KI * err * ctrl_dt, FWS_I_MIN), FWS_I_MAX);
                fws_pwm = fminf(fmaxf(out, 0.0f), 1.0f);
                if (t_aus > t_soll + FWS_OVERSHOOT_OFF_K) fws_pwm = 0.0f;
            }
            if (!tapping) fws_i = 0.0f;
            hal_set_ssr_duty(SSR_PUMP_FW, fws_pwm);
        }

        /* Alle 1000 ms (1 Hz): langsame Sensoren, Wochenprogramme und sämtliche Anlagenregler berechnen */
        if (++tick_1s >= TICKS_1S) {
            tick_1s = 0;
            hal_update_slow_sensors();
	    // Aktuelle Werte aus Konfiguration & Wochenprogramm übernehmen

    	    t_soll = config_get_active_fwe_soll(&g_cfg);
            hg1.enabled = g_cfg.hg1_enabled; hg1.slope = g_cfg.hg1_slope; hg1.parallel_shift = g_cfg.hg1_parallel;
            hg1.min_vl_temp = g_cfg.hg1_min_vl; hg1.max_vl_temp = g_cfg.hg1_max_vl; hg1.summer_cutoff_c = g_cfg.hg1_summer_off;
            hg1.pmin = g_cfg.hg1_pmin; hg1.pmax = g_cfg.hg1_pmax; hg1.mixer_gain = g_cfg.hg1_mixer_gain;

            hg2.enabled = g_cfg.hg2_enabled; hg2.slope = g_cfg.hg2_slope; hg2.parallel_shift = g_cfg.hg2_parallel;
            hg2.min_vl_temp = g_cfg.hg2_min_vl; hg2.max_vl_temp = g_cfg.hg2_max_vl; hg2.summer_cutoff_c = g_cfg.hg2_summer_off;
            hg2.pmin = g_cfg.hg2_pmin; hg2.pmax = g_cfg.hg2_pmax; hg2.mixer_gain = g_cfg.hg2_mixer_gain;

            // A) Frischwasserstation: Stellwert rechnet der schnelle Regler oben, hier nur das Lernen im Sekundentakt

            float flow = g_flow_l_min, t_ein = hal_get_temp(SENS_FWE_EIN), t_aus = hal_get_temp(SENS_FWE_AUS);

            if (tapping) {
                /* Online-Training des neuronalen Netzes anhand des um DEADTIME_STEPS verzögerten Regelfehlers */
                HistoryStep *past = &hist[h_idx];
                if (past->valid && t_ein > t_soll + FWS_NN_LEARN_MIN_DIFF_K) {
                    nn_train_delayed(&nn, past, (t_soll - t_aus) / NN_NORM_ERR_DIV);
                    train_steps++; learned = true;
                }
                memcpy(past->inputs, nn_in, sizeof(nn_in)); memcpy(past->hidden_out, nn.hidden_out, sizeof(nn.hidden_out));
                past->final_out = nn.final_out; past->valid = true; h_idx = (h_idx + 1) % DEADTIME_STEPS;
            }

            // B) Heizkreise, Wärmequellen & Solar

            bool excess = (solar.excess_active || wq.wq1_excess);
            heating_update_1s(&hg1, hal_get_temp(SENS_AUSSEN), regel_temp(SENS_HG1_VL), regel_temp(SENS_HG1_RL), config_get_active_hg_shift(&g_cfg, 1), excess);
            heating_update_1s(&hg2, hal_get_temp(SENS_AUSSEN), regel_temp(SENS_HG2_VL), regel_temp(SENS_HG2_RL), config_get_active_hg_shift(&g_cfg, 2), excess);

            float max_hg = fmaxf(hg1.active ? hg1.target_vl : 0.0f, hg2.active ? hg2.target_vl : 0.0f);
            /* Ungültiger WQ1-Vorlauffühler wird wie ein Kabelbruch behandelt: Ladepumpe vorsorglich auf 100 % */
            wq_update_1s(&wq, &g_cfg, regel_temp(SENS_WQ1_VL), hal_get_temp(SENS_SP_KO),
                         hal_get_temp(SENS_SP_KU), hal_get_temp_valid(SENS_SP_KU),
                         hal_get_temp(SENS_SP_R1), hal_get_temp_valid(SENS_SP_R1),
                         hal_get_temp(SENS_SP_R2), t_soll, max_hg, hal_get_temp(SENS_WQ2_VL));
            solar_update_1s(&solar, &g_cfg, regel_temp(SENS_SOL_KOLL), regel_temp(SENS_SOL_VL), regel_temp(SENS_SP_R2), regel_temp(SENS_SP_KO));

            // C) LCD-Update

            lcd_tick_1s(&lcd, &g_cfg);
            lcd_update_system(&lcd, &g_cfg, t_soll, t_ein, t_aus, hal_get_temp(SENS_FWE_ZIRK), flow, fws_pwm, zirk_on, train_steps,
                &solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_R2),
                &hg1, &hg2, hal_get_temp(SENS_AUSSEN), &wq, hal_get_temp(SENS_WQ1_VL));

            // D) Web- & CSV-Telemetrie

            float temperatures[SENS_COUNT];
            bool temperature_valid[SENS_COUNT];
            float outputs[OUT_COUNT];
            for (int i = 0; i < SENS_COUNT; i++) {
                temperatures[i] = hal_get_temp((SensorId)i);
                temperature_valid[i] = hal_get_temp_valid((SensorId)i);
            }
            for (int i = 0; i < OUT_COUNT; i++) outputs[i] = hal_get_output_value((uint8_t)i);

            telemetry_update_1s(&g_cfg, t_soll, t_ein, t_aus, hal_get_temp(SENS_FWE_ZIRK), flow, fws_pwm, zirk_on, train_steps, nn_corr,
                &solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SOL_VL), hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_KU),
                hal_get_temp(SENS_SP_R1), hal_get_temp(SENS_SP_R2), &hg1, hal_get_temp(SENS_HG1_VL), hal_get_temp(SENS_HG1_RL),
                &hg2, hal_get_temp(SENS_HG2_VL), hal_get_temp(SENS_HG2_RL), hal_get_temp(SENS_AUSSEN),
                &wq, hal_get_temp(SENS_WQ1_VL), hal_get_temp(SENS_WQ1_RL), temperatures, temperature_valid, outputs);

            // E) Lebenszeichen erst nach einem vollständigen Regeldurchlauf senden

            watchdog_ping();
        }
        usleep(LOOP_PERIOD_US);
    }

    /* 5. Geordnetes Herunterfahren: Threads beenden, Lernstände & Konfiguration speichern, GPIOs freigeben */
    printf("\n[SYSTEM] Beende Steuerung sicher...\n");
    pthread_join(t_ssr, NULL);
    pthread_cancel(t_pps); pthread_join(t_pps, NULL);
    if (learned) nn_save_weights(&nn, train_steps);
    if (lcd.config_dirty) config_save(&g_cfg);
    lcd_cleanup(&lcd);
    hal_cleanup_all();
    return 0;
}
