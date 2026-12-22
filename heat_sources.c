#include "heat_sources.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static inline float clampf(float val, float min_v, float max_v) {
    if (val < min_v) return min_v;
    if (val > max_v) return max_v;
    return val;
}

void wq_init(HeatSourceController *wq, bool wq2_enable, bool wq2_rla) {
    memset(wq, 0, sizeof(HeatSourceController));
    wq->wq2_enabled = wq2_enable;
    wq->wq2_has_rla = wq2_rla;
    hw_set_wq1_outputs(0.0f, 0.0f, false, false);
    hw_set_wq2_outputs(0.0f, 0.0f, false, false);
}

void wq_update_1s(HeatSourceController *wq,
                  float t_wq1_vl, float t_wq1_rl,
                  float t_wq2_vl, float t_wq2_rl,
                  float t_sp_ko, float t_sp_r1, float t_sp_r2,
                  float t_ww_soll, float max_hg_vl_soll) {

    (void)t_wq1_rl;
    (void)t_wq2_vl;

    // ========================================================================
    // 1. WQ1: HOLZVERGASER (nicht schaltbar, eigene RLA)
    // ========================================================================
    bool wq1_sensors_ok = (t_wq1_vl > -25.0f && t_wq1_vl < 120.0f);

    if (!wq1_sensors_ok) {
        wq->wq1_active   = false;
        wq->wq1_rla_pwm  = 0.0f;
        wq->wq1_pump_pwm = 0.0f;
        wq->wq1_fg_valve = false;
    } else {
        // Einschalten ab 62°C Vorlauf, Ausschalten unter 54°C oder wenn Puffer R2 wärmer ist
        if (!wq->wq1_active && t_wq1_vl >= 62.0f && t_wq1_vl > (t_sp_r2 + 3.0f)) {
            wq->wq1_active = true;
            printf("[WQ1] Holzvergaser Speichereinspeisung EIN (VL=%.1f C)\n", t_wq1_vl);
        } else if (wq->wq1_active && (t_wq1_vl < 54.0f || t_wq1_vl <= (t_sp_r2 + 1.5f))) {
            wq->wq1_active = false;
            wq->wq1_lock_timer_s = WQ1_POST_LOCK_S; // 20 Min. Glutstock-Sperre für WQ2
            printf("[WQ1] Holzvergaser AUS -> Starte 20m Sperrzeit fuer WQ2\n");
        }

        if (wq->wq1_active) {
            wq->wq1_lock_timer_s = WQ1_POST_LOCK_S;
            wq->wq1_rla_pwm  = 0.0f; // Eigene RLA am Kessel -> Ausgang ungenutzt
            wq->wq1_fg_valve = true;

            if (t_wq1_vl >= WQ1_OVERHEAT_C) {
                wq->wq1_pump_pwm = 1.0f; // Überhitzungsschutz: 100%
            } else {
                float vl_err = t_wq1_vl - WQ1_TARGET_VL_C;
                wq->wq1_pump_pwm = clampf(0.35f + vl_err * 0.06f, 0.25f, 1.0f);
            }
        } else {
            wq->wq1_rla_pwm  = 0.0f;
            wq->wq1_pump_pwm = 0.0f;
            wq->wq1_fg_valve = false;
            if (wq->wq1_lock_timer_s > 0) wq->wq1_lock_timer_s--;
        }
    }
    hw_set_wq1_outputs(0.0f, wq->wq1_pump_pwm, wq->wq1_fg_valve, false);

    // ========================================================================
    // 2. WQ2: WÄRMEPUMPE (schaltbar, aktuell wq2_enabled = false)
    // ========================================================================
    bool wq1_blocking = (wq->wq1_active || wq->wq1_lock_timer_s > 0);

    if (!wq->wq2_enabled || wq1_blocking) {
        wq->wq2_request  = false;
        wq->wq2_rla_pwm  = 0.0f;
        wq->wq2_pump_pwm = 0.0f;
        wq->wq2_fg_valve = false;
    } else {
        // Wärmebedarf prüfen (Warmwasser-Kuppel T-SP-KO oder Heizungs-Reserve T-SP-R1)
        float ww_req_on  = t_ww_soll + 3.0f;
        float ww_req_off = t_ww_soll + 8.0f;
        float hg_req_on  = (max_hg_vl_soll > 20.0f) ? (max_hg_vl_soll + 2.0f) : 0.0f;
        float hg_req_off = (max_hg_vl_soll > 20.0f) ? (max_hg_vl_soll + 7.0f) : 0.0f;

        bool need_heat = (t_sp_ko < ww_req_on) || (hg_req_on > 0.0f && t_sp_r1 < hg_req_on);
        bool done_heat = (t_sp_ko >= ww_req_off) && (hg_req_off == 0.0f || t_sp_r1 >= hg_req_off);

        if (!wq->wq2_request && need_heat) {
            wq->wq2_request = true;
            printf("[WQ2] Wärmepumpe angefordert (KO=%.1f C, R1=%.1f C)\n", t_sp_ko, t_sp_r1);
        } else if (wq->wq2_request && done_heat) {
            wq->wq2_request = false;
            printf("[WQ2] Wärmepumpe Ziel erreicht -> AUS\n");
        }

        if (wq->wq2_request) {
            wq->wq2_fg_valve = true;
            wq->wq2_pump_pwm = 1.0f; // Wärmepumpen benötigen konstanten Mindestvolumenstrom
            wq->wq2_rla_pwm  = (wq->wq2_has_rla && t_wq2_rl < 35.0f) ? 0.50f : 0.0f;
        } else {
            wq->wq2_fg_valve = false;
            wq->wq2_pump_pwm = 0.0f;
            wq->wq2_rla_pwm  = 0.0f;
        }
    }
    hw_set_wq2_outputs(wq->wq2_rla_pwm, wq->wq2_pump_pwm, wq->wq2_fg_valve, wq->wq2_request);

    // Gesamtstatus für Solar-Zieltemperaturregelung aktualisieren
    wq->any_wq_active = (wq->wq1_fg_valve || wq->wq2_request);
    wq->active_target_temp = wq->wq1_fg_valve ? WQ1_TARGET_VL_C : fmaxf(t_ww_soll + 5.0f, max_hg_vl_soll + 5.0f);
}
