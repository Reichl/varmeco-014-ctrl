#include "heat_sources.h"
#include <string.h>
#include <time.h>

static inline float clampf(float v, float mn, float mx) { return v < mn ? mn : (v > mx ? mx : v); }

/* Initialisiert die Wärmequellen-Steuerung (Holzvergaser WQ1 & Wärmepumpe WQ2) im Ruhezustand */
void wq_init(HeatSourceController *wq) {
    memset(wq, 0, sizeof(HeatSourceController));
    hw_set_wq1_outputs(0.0f, 0.0f, false, false);
    hw_set_wq2_outputs(0.0f, 0.0f, false, false);
}

/* Regelt im 1-Sekunden-Takt die Pufferbeladung durch Holzvergaser (WQ1) und Wärmepumpe (WQ2) */
void wq_update_1s(HeatSourceController *wq, const SystemConfig *cfg,
                  float t_wq1_vl, float t_sp_ko, float t_sp_ku, bool t_sp_ku_valid,
                  float t_sp_r1, bool t_sp_r1_valid, float t_sp_r2,
                  float t_ww_soll, float max_hg_vl_soll, float t_wq2_vl) {
    time_t now = time(NULL);
    struct tm local_now;
    wq->wq1_af = localtime_r(&now, &local_now) &&
                 wq1_af_should_request(cfg, (local_now.tm_wday + 6) % 7,
                                       local_now.tm_hour * 60 + local_now.tm_min,
                                       t_sp_ku, t_sp_ku_valid, t_sp_r1, t_sp_r1_valid);

    /* 1. Fühler-Plausibilitätsprüfung für den Holzvergaser (WQ1) */
    if (t_wq1_vl > SENSOR_OPEN_C) {
        /* Kabelbruch oder echte Überhitzung: Wärme abführen, Pumpe 100 %. wq1_excess bleibt unverändert */
        wq->wq1_active = wq->wq1_fg_valve = true;
        wq->wq1_pump_pwm = WQ_EXCESS_PUMP_DUTY;
        wq->wq1_lock_timer_s = (uint32_t)cfg->wq1_lock_min * 60U;
    } else if (t_wq1_vl < SENSOR_SHORT_C) {
        wq->wq1_active = wq->wq1_fg_valve = wq->wq1_excess = false;
        wq->wq1_pump_pwm = 0.0f;
    } else {
        /* Hysterese für Einspeisestart (Kessel >= BTemp + Hyst UND wärmer als Puffer-R2) und Stopp */
        bool r2_ok = sensor_temp_ok(t_sp_r2); /* defekter R2-Fühler darf eine laufende Ladepumpe nicht stoppen */
        float start_t = cfg->wq1_btemp_min + cfg->wq1_hyst;
        if (!wq->wq1_active && t_wq1_vl >= start_t && (!r2_ok || t_wq1_vl > (t_sp_r2 + WQ1_START_SP_DIFF_K))) {
            wq->wq1_active = true;
        } else if (wq->wq1_active && (t_wq1_vl < cfg->wq1_btemp_min || (r2_ok && t_wq1_vl <= t_sp_r2))) {
            wq->wq1_active = false;
            wq->wq1_excess = false;
            wq->wq1_lock_timer_s = (uint32_t)cfg->wq1_lock_min * 60U;
        }

        if (wq->wq1_active) {
            /* Solange der Holzvergaser läuft, bleibt die Nachlauf-Sperrzeit für WQ2 voll aufgezogen */
            wq->wq1_lock_timer_s = (uint32_t)cfg->wq1_lock_min * 60U;
            wq->wq1_fg_valve = true;

            /* Übertemperatur-Schutz (>= 83 °C): Pumpe auf 100 % und Zwangsabnahme über Heizkreise */
            if (t_wq1_vl >= cfg->wq1_excess_on) wq->wq1_excess = true;
            else if (t_wq1_vl <= cfg->wq1_excess_off) wq->wq1_excess = false;

            if (wq->wq1_excess) {
                wq->wq1_pump_pwm = WQ_EXCESS_PUMP_DUTY;
            } else {
                /* Drehzahlmodulation der Ladepumpe proportional zur Kessel-Übertemperatur (Pmin..Pmax) */
                float diff = t_wq1_vl - cfg->wq1_btemp_min;
                float ratio = clampf((diff - WQ1_RAMP_DIFF_START_K) / (WQ1_RAMP_DIFF_END_K - WQ1_RAMP_DIFF_START_K), 0.0f, 1.0f);
                wq->wq1_pump_pwm = cfg->wq1_pmin + ratio * (cfg->wq1_pmax - cfg->wq1_pmin);
            }
        } else {
            wq->wq1_fg_valve = wq->wq1_excess = false;
            wq->wq1_pump_pwm = 0.0f;
            if (wq->wq1_lock_timer_s > 0) wq->wq1_lock_timer_s--;
        }
    }
    hw_set_wq1_outputs(0.0f, wq->wq1_pump_pwm, wq->wq1_fg_valve, wq->wq1_af);

    /* 2. Backup-Wärmequelle (WQ2 / Wärmepumpe): gesperrt, solange WQ1 aktiv oder Sperrzeit läuft */
    if (cfg->wq2_enabled && t_wq2_vl > SENSOR_OPEN_C) {
        /* Kabelbruch oder echte Überhitzung: keine Anforderung, Wärme abführen (auch während der WQ1-Sperre) */
        wq->wq2_request = false;
        wq->wq2_fg_valve = true;
        wq->wq2_pump_pwm = WQ_EXCESS_PUMP_DUTY;
        wq->wq2_rla_pwm = 0.0f;
    } else if (!cfg->wq2_enabled || t_wq2_vl < SENSOR_SHORT_C || wq->wq1_active || wq->wq1_lock_timer_s > 0) {
        wq->wq2_request = wq->wq2_fg_valve = false;
        wq->wq2_pump_pwm = wq->wq2_rla_pwm = 0.0f;
    } else {
        /* Anforderung mit Hysterese bei Warmwasser-Unterdeckung (SP-KO) oder Heizkreisbedarf (SP-R1) */
        bool ko_ok = sensor_temp_ok(t_sp_ko), r1_ok = sensor_temp_ok(t_sp_r1); /* defekte Fühler fordern nicht an */
        bool need = (ko_ok && t_sp_ko < t_ww_soll + WQ2_WW_ON_DIFF_K) ||
                    (r1_ok && max_hg_vl_soll > WQ2_HG_MIN_ACTIVE_C && t_sp_r1 < max_hg_vl_soll + WQ2_HG_ON_DIFF_K);
        bool done = (!ko_ok || t_sp_ko >= t_ww_soll + WQ2_WW_OFF_DIFF_K) &&
                    (!r1_ok || max_hg_vl_soll <= WQ2_HG_MIN_ACTIVE_C || t_sp_r1 >= max_hg_vl_soll + WQ2_HG_OFF_DIFF_K);
        if (!wq->wq2_request && need) wq->wq2_request = true;
        else if (wq->wq2_request && done) wq->wq2_request = false;

        wq->wq2_fg_valve = wq->wq2_request;
        wq->wq2_pump_pwm = wq->wq2_request ? WQ2_PUMP_DUTY : 0.0f;
    }

    hw_set_wq2_outputs(0.0f, wq->wq2_pump_pwm, wq->wq2_fg_valve, wq->wq2_request);
    wq->any_wq_active = (wq->wq1_fg_valve || wq->wq2_request);
}

bool wq1_af_should_request(const SystemConfig *cfg, int weekday, int minute_of_day,
                           float t_sp_ku, bool t_sp_ku_valid,
                           float t_sp_r1, bool t_sp_r1_valid) {
    if (!config_wq1_window_active(cfg, weekday, minute_of_day)) return false;
    return (t_sp_ku_valid && t_sp_ku < cfg->wq1_min_ku) ||
           (t_sp_r1_valid && t_sp_r1 < cfg->wq1_min_r1);
}
