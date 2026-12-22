#define _GNU_SOURCE
#include "fws_control.h"
#include "hal_odroid.h"
#include "config.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"
#include "web_telemetry.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <math.h>
#include <signal.h>
#include <pthread.h>

volatile sig_atomic_t g_running = 1;
volatile float g_flow_l_min = 0.0f;
volatile uint64_t g_last_pps_ns = 0;

void handle_signal(int sig) { (void)sig; g_running = 0; }

int main(void) {
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    printf("=== Varmeco/Sandler SYSTEM 014-2 (Odroid-U3) ===\n");
    if (!hal_init_all()) { fprintf(stderr, "[FEHLER] Hardware-Init!\n"); return 1; }

    telemetry_init();

    SystemConfig cfg;
    config_load(&cfg);

    LcdDisplay lcd;
    lcd_init(&lcd);

    NeuralNet nn;
    uint32_t train_steps = 0;
    if (!nn_load_weights(&nn, &train_steps)) nn_init(&nn);

    HistoryStep hist[DEADTIME_STEPS];
    memset(hist, 0, sizeof(hist));
    int h_idx = 0;

    ZirkController zirk;
    zirk_init(&zirk);

    SolarController solar;
    solar_init(&solar);

    HeatingCircuit hg1, hg2;
    heating_init(&hg1, 1, cfg.hg1_slope, cfg.hg1_parallel, cfg.hg1_min_vl, cfg.hg1_max_vl, cfg.hg1_summer_off);
    heating_init(&hg2, 2, cfg.hg2_slope, cfg.hg2_parallel, cfg.hg2_min_vl, cfg.hg2_max_vl, cfg.hg2_summer_off);

    HeatSourceController wq;
    wq_init(&wq, cfg.wq2_enabled, cfg.wq2_has_rla);

    pthread_t t_ssr, t_pps;
    pthread_create(&t_ssr, NULL, ssr_pwm_thread, NULL);
    pthread_create(&t_pps, NULL, pps_flow_thread, NULL);

    float t_soll = config_get_active_fwe_soll(&cfg);
    float t_aus_prev = hal_get_temp(SENS_FWE_AUS), fws_pwm = 0.0f;
    int tick_20ms = 0, tick_50ms = 0, tick_1s = 0;
    bool was_tap = false, learned = false;

    while (g_running) {
        if (++tick_20ms >= 2) { tick_20ms = 0; hal_update_fast_sensors(); }
        bool zirk_on = zirk_update_10ms(&zirk, g_flow_l_min, hal_get_temp(SENS_FWE_EIN), hal_get_temp(SENS_FWE_ZIRK), t_soll);

        if (++tick_50ms >= 5) {
            tick_50ms = 0;
            if (lcd_handle_keys(&lcd, hw_read_keys(), &cfg)) {
                t_soll = config_get_active_fwe_soll(&cfg);
                lcd_update_system(&lcd, &cfg, t_soll, hal_get_temp(SENS_FWE_EIN), hal_get_temp(SENS_FWE_AUS),
                    hal_get_temp(SENS_FWE_ZIRK), g_flow_l_min, fws_pwm, zirk_on, train_steps,
                    &solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_R2),
                    &hg1, &hg2, hal_get_temp(SENS_AUSSEN), &wq, hal_get_temp(SENS_WQ1_VL));
            }
        }

        if (++tick_1s >= 100) {
            tick_1s = 0;
            hal_update_slow_sensors();
            if (get_time_ns() - g_last_pps_ns > 1000000000ULL) g_flow_l_min = 0.0f;

            // Aktuelle Werte aus Konfiguration & Wochenprogramm übernehmen
            t_soll = config_get_active_fwe_soll(&cfg);
            float shift_hg1 = config_get_active_hg_shift(&cfg, 1);
            float shift_hg2 = config_get_active_hg_shift(&cfg, 2);

            hg1.enabled = cfg.hg1_enabled; hg1.slope = cfg.hg1_slope; hg1.parallel_shift = cfg.hg1_parallel;
            hg1.min_vl_temp = cfg.hg1_min_vl; hg1.max_vl_temp = cfg.hg1_max_vl; hg1.summer_cutoff_c = cfg.hg1_summer_off;
            hg2.enabled = cfg.hg2_enabled; hg2.slope = cfg.hg2_slope; hg2.parallel_shift = cfg.hg2_parallel;
            hg2.min_vl_temp = cfg.hg2_min_vl; hg2.max_vl_temp = cfg.hg2_max_vl; hg2.summer_cutoff_c = cfg.hg2_summer_off;
            wq.wq2_enabled = cfg.wq2_enabled;

            // A) Frischwasserstation
            float flow = g_flow_l_min, t_ein = hal_get_temp(SENS_FWE_EIN), t_aus = hal_get_temp(SENS_FWE_AUS);
            float dt_aus = t_aus - t_aus_prev; t_aus_prev = t_aus;

            if (t_aus >= cfg.fwe_max_temp) fws_pwm = 0.0f;
            else if (flow < 0.5f && !zirk_on) {
                fws_pwm = 0.0f;
                for (int i = 0; i < DEADTIME_STEPS; i++) hist[i].valid = false;
                if (was_tap && learned) { nn_save_weights(&nn, train_steps); learned = false; }
                was_tap = false;
            } else if (flow < 0.5f && zirk_on) {
                fws_pwm = (t_aus < t_soll) ? fminf(fmaxf(0.15f + (t_soll - t_aus) * 0.03f, 0.15f), 0.45f) : 0.0f;
            } else {
                was_tap = true;
                float in[INPUT_NODES] = { t_soll/100.0f, t_aus/100.0f, (t_soll-t_aus)/50.0f, t_ein/100.0f, flow/30.0f, dt_aus/10.0f };
                float nn_out = nn_forward(&nn, in);
                float ff = (flow * (t_soll - 12.0f)) / (25.0f * fmaxf(t_ein - 15.0f, 5.0f));
                fws_pwm = fminf(fmaxf(ff + (nn_out - 0.5f), 0.0f), 1.0f);

                HistoryStep *past = &hist[h_idx];
                if (past->valid && t_ein > t_soll + 3.0f) {
                    nn_train_delayed(&nn, past, (t_soll - t_aus) / 50.0f);
                    train_steps++; learned = true;
                }
                memcpy(past->inputs, in, sizeof(in)); memcpy(past->hidden_out, nn.hidden_out, sizeof(nn.hidden_out));
                past->final_out = nn_out; past->valid = true; h_idx = (h_idx + 1) % DEADTIME_STEPS;
            }
            hal_set_ssr_duty(SSR_PUMP_FW, fws_pwm);

            // B) Heizkreise, Wärmequellen & Solar
            bool excess = (solar.overheated || hal_get_temp(SENS_WQ1_VL) >= cfg.wq1_overheat);
            heating_update_1s(&hg1, hal_get_temp(SENS_AUSSEN), hal_get_temp(SENS_HG1_VL), hal_get_temp(SENS_HG1_RL), shift_hg1, excess);
            heating_update_1s(&hg2, hal_get_temp(SENS_AUSSEN), hal_get_temp(SENS_HG2_VL), hal_get_temp(SENS_HG2_RL), shift_hg2, excess);

            float max_hg = fmaxf(hg1.active ? hg1.target_vl : 0.0f, hg2.active ? hg2.target_vl : 0.0f);
            wq_update_1s(&wq, hal_get_temp(SENS_WQ1_VL), hal_get_temp(SENS_WQ1_RL), hal_get_temp(SENS_WQ2_VL), hal_get_temp(SENS_WQ2_RL),
                         hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_R1), hal_get_temp(SENS_SP_R2), t_soll, max_hg);
            solar_update_1s(&solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SOL_VL), hal_get_temp(SENS_SP_R2), hal_get_temp(SENS_SP_KO),
                            wq.any_wq_active, wq.active_target_temp);

            // C) LCD-Update
            lcd_tick_1s(&lcd, &cfg);
            lcd_update_system(&lcd, &cfg, t_soll, t_ein, t_aus, hal_get_temp(SENS_FWE_ZIRK), flow, fws_pwm, zirk_on, train_steps,
                &solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_R2),
                &hg1, &hg2, hal_get_temp(SENS_AUSSEN), &wq, hal_get_temp(SENS_WQ1_VL));
            // D) Web- & CSV-Telemetrie
            telemetry_update_1s(&cfg,
                t_soll, t_ein, t_aus, hal_get_temp(SENS_FWE_ZIRK),
                flow, fws_pwm, zirk_on, train_steps,
                &solar, hal_get_temp(SENS_SOL_KOLL), hal_get_temp(SENS_SOL_VL),
                hal_get_temp(SENS_SP_KO), hal_get_temp(SENS_SP_KU),
                hal_get_temp(SENS_SP_R1), hal_get_temp(SENS_SP_R2),
                &hg1, hal_get_temp(SENS_HG1_VL), hal_get_temp(SENS_HG1_RL),
                &hg2, hal_get_temp(SENS_HG2_VL), hal_get_temp(SENS_HG2_RL),
                hal_get_temp(SENS_AUSSEN),
                &wq, hal_get_temp(SENS_WQ1_VL), hal_get_temp(SENS_WQ1_RL));
	}
        usleep(10000);
    }

    printf("\n[SYSTEM] Beende Steuerung sicher...\n");
    pthread_join(t_ssr, NULL);
    pthread_cancel(t_pps);
    pthread_join(t_pps, NULL);
    if (learned) nn_save_weights(&nn, train_steps);
    if (lcd.config_dirty) config_save(&cfg);
    lcd_cleanup(&lcd);
    hal_cleanup_all();
    return 0;
}
