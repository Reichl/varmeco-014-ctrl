#include "solar.h"
#include <string.h>

static inline float clampf(float v, float mn, float mx) { return v < mn ? mn : (v > mx ? mx : v); }

/* Initialisiert die Solarregelung und schaltet Pumpen sowie Freigabeventil aus */
void solar_init(SolarController *sc) {
    memset(sc, 0, sizeof(SolarController));
    hw_set_sol_kol_pwm(0.0f); hw_set_sol_hk_pwm(0.0f); hw_set_sol_fg_valve(false);
}

/* Regelt im 1-Sekunden-Takt Kollektorpumpe, Sekundär-Ladepumpe (PWM) und Übertemperaturschutz */
void solar_update_1s(SolarController *sc, const SystemConfig *cfg,
                     float t_koll, float t_sol_vl, float t_sp_r2, float t_sp_ko) {
    /* 1. Plausibilitätsprüfung der Solar- und Speicherfühler */
    if (!sensor_temp_ok(t_koll) || !sensor_temp_ok(t_sol_vl) ||
        !sensor_temp_ok(t_sp_r2) || !sensor_temp_ok(t_sp_ko)) {
        sc->kol_pump_on = sc->hk_pump_on = sc->fg_valve_on = sc->excess_active = false;
        sc->kol_pwm = sc->hk_pwm = 0.0f;
        hw_set_sol_kol_pwm(0.0f); hw_set_sol_hk_pwm(0.0f); hw_set_sol_fg_valve(false);
        return;
    }

    /* 2. Übertemperatur-Erkennung am Solarvorlauf (>= 90 °C) zur Zwangsabnahme über die Heizkreise */
    if (t_sol_vl >= cfg->sol_excess_on) sc->excess_active = true;
    else if (t_sol_vl <= cfg->sol_excess_off) sc->excess_active = false;

    /* 3. Einschalt-/Ausschalthysterese (dT_on / dT_off) sowie Maximaltemperatur-Begrenzung des Speichers */
    float dt_koll = t_koll - t_sp_r2;
    if (t_sp_ko >= cfg->sol_max_sp_ko && !sc->excess_active) {
        sc->kol_pump_on = false;
    } else if (!sc->kol_pump_on && dt_koll >= cfg->sol_dt_on) {
        sc->kol_pump_on = true;
    } else if (sc->kol_pump_on && dt_koll <= (cfg->sol_dt_off < cfg->sol_dt_on ? cfg->sol_dt_off : cfg->sol_dt_on - 1.0f)) {
        /* Ausschaltschwelle bleibt immer unter der Einschaltschwelle, sonst würde die Pumpe takten */
        sc->kol_pump_on = false;
    }

    /* 4. Drehzahlregelung der Sekundär-Ladepumpe (HK-P) proportional zur Temperaturdifferenz (6 K..12 K) */
    if (!sc->kol_pump_on) {
        sc->hk_pump_on = sc->fg_valve_on = false;
        sc->kol_pwm = sc->hk_pwm = 0.0f;
    } else {
        sc->kol_pwm = SOL_KOL_PUMP_DUTY;
        sc->hk_pump_on = true;
        sc->fg_valve_on = true;

        if (sc->excess_active) {
            sc->hk_pwm = SOL_KOL_PUMP_DUTY;
        } else {
            float dt_vl = t_sol_vl - t_sp_r2;
            float ratio = clampf((dt_vl - SOL_RAMP_DIFF_START_K) / (SOL_RAMP_DIFF_END_K - SOL_RAMP_DIFF_START_K), 0.0f, 1.0f);
            sc->hk_pwm = cfg->sol_pmin + ratio * (cfg->sol_pmax - cfg->sol_pmin);
        }
    }
    hw_set_sol_kol_pwm(sc->kol_pwm);
    hw_set_sol_hk_pwm(sc->hk_pwm);
    hw_set_sol_fg_valve(sc->fg_valve_on);
}
