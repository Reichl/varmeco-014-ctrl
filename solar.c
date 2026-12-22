#include "solar.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static inline float clampf(float val, float min_v, float max_v) {
    if (val < min_v) return min_v;
    if (val > max_v) return max_v;
    return val;
}

void solar_init(SolarController *sc) {
    memset(sc, 0, sizeof(SolarController));
    hw_set_sol_kol_pwm(0.0f);
    hw_set_sol_hk_pwm(0.0f);
    hw_set_sol_fg_valve(false);
}

void solar_update_1s(SolarController *sc, float t_koll, float t_sol_vl,
                     float t_sp_r2, float t_sp_ko, bool wq_active, float wq_target_temp) {
    // 1. Sensor-Plausibilitaetspruefung (Varmeco: >100C offen, <-27C Kurzschluss)
    // Hinweis: Kollektor darf bis 150C heiss werden, daher dort Grenze erst bei 180C
    if (t_koll < -25.0f || t_koll > 180.0f ||
        t_sol_vl < -25.0f || t_sol_vl > 100.0f ||
        t_sp_r2 < -25.0f || t_sp_r2 > 100.0f) {
        sc->kol_pump_on = false;
        sc->hk_pump_on  = false;
        sc->fg_valve_on = false;
        sc->kol_pwm = 0.0f;
        sc->hk_pwm  = 0.0f;
        hw_set_sol_kol_pwm(0.0f);
        hw_set_sol_hk_pwm(0.0f);
        hw_set_sol_fg_valve(false);
        return;
    }

    // 2. Kollektor-Ueberhitzungsschutz (Dampfschutz)
    if (t_koll >= SOL_KOLL_STAGNATION_C) {
        sc->overheated = true;
    } else if (t_koll <= SOL_KOLL_RESTART_C) {
        sc->overheated = false;
    }

    // 3. Primaerkreis (SOL-KOL-P) Hysterese & Speicher-Maximaltemperatur
    float dt_koll = t_koll - t_sp_r2;

    if (sc->overheated || t_sp_ko >= SOL_MAX_STORAGE_C) {
        sc->kol_pump_on = false;
    } else if (!sc->kol_pump_on && dt_koll >= SOL_DT_ON_K) {
        sc->kol_pump_on = true;
        printf("[SOLAR] Start Primaerkreis (Koll=%.1f C, R2=%.1f C)\n", t_koll, t_sp_r2);
    } else if (sc->kol_pump_on && dt_koll <= SOL_DT_OFF_K) {
        sc->kol_pump_on = false;
        printf("[SOLAR] Stopp Primaerkreis (dT=%.1f K)\n", dt_koll);
    }

    // 4. Leistungsregelung Primaerpumpe & Sekundaerkreis (SOL-HK-P)
    if (!sc->kol_pump_on) {
        sc->kol_pwm     = 0.0f;
        sc->hk_pump_on  = false;
        sc->hk_pwm      = 0.0f;
        sc->fg_valve_on = false;
    } else {
        sc->runtime_s++;

        // Primaerpumpe (SOL-KOL-P): Drehzahl proportional zur Uebertemperatur (30% .. 100%)
        sc->kol_pwm = clampf(0.30f + (dt_koll - SOL_DT_OFF_K) * 0.05f, 0.30f, 1.0f);

        // Sekundaerpumpe (SOL-HK-P) startet erst, wenn Waermetauscher-Vorlauf warm genug ist
        float min_vl_temp = t_sp_r2 + SOL_SEC_MIN_DT_K;
        if (!sc->hk_pump_on && t_sol_vl >= min_vl_temp) {
            sc->hk_pump_on = true;
            printf("[SOLAR] Start Sekundaerkreis & Ventil (T-SOL-VL=%.1f C)\n", t_sol_vl);
        } else if (sc->hk_pump_on && t_sol_vl < (t_sp_r2 + 2.0f)) {
            sc->hk_pump_on = false;
            printf("[SOLAR] Stopp Sekundaerkreis (T-SOL-VL=%.1f C)\n", t_sol_vl);
        }

        if (sc->hk_pump_on) {
            // Zieltemperatur: Entweder WQ-Zieltemperatur (bei Parallelbetrieb) oder R2 + 8 K
            float target_vl = wq_active ? wq_target_temp : (t_sp_r2 + 8.0f);
            float err = t_sol_vl - target_vl; // Positiv = heisser als Ziel -> schneller foerdern
            sc->hk_pwm = clampf(0.25f + err * 0.06f, 0.25f, 1.0f);
        } else {
            sc->hk_pwm = 0.0f;
        }

        // Freigabeventil Solar (SOL-FG-V) immer EIN, wenn beide Pumpen laufen
        sc->fg_valve_on = (sc->kol_pump_on && sc->hk_pump_on);
    }

    // 5. Hardware-Ausgaenge setzen
    hw_set_sol_kol_pwm(sc->kol_pwm);
    hw_set_sol_hk_pwm(sc->hk_pwm);
    hw_set_sol_fg_valve(sc->fg_valve_on);
}
