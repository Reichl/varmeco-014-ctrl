#ifndef SOLAR_H
#define SOLAR_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

// Kennlinien- und Plausibilitaetskonstanten Solar
#define SOL_KOLL_SENS_MIN_C     -25.0f
#define SOL_KOLL_SENS_MAX_C     180.0f
#define SOL_VL_SENS_MAX_C       110.0f
#define SOL_SP_SENS_MAX_C       100.0f
#define SOL_KOL_PUMP_DUTY       1.00f   // Kollektorpumpe fest auf 100%
#define SOL_RAMP_DIFF_START_K   6.0f    // Ab 6.0 K Diff -> Pmin (20%)
#define SOL_RAMP_DIFF_END_K     12.0f   // Ab 12.0 K Diff -> Pmax (100%)


/* Linux GPIO-Line- und Thermal-Zone-Namen für Solarpumpen, Umschaltventil und Fühler */
#define LINE_SOL_KOL_P  "SOL-KOL-P"
#define LINE_SOL_HK_P   "SOL-HK-P"
#define LINE_SOL_FG_V   "SOL-FG-V"
#define TZ_SOL_KOLL     "T-SOL-Koll"
#define TZ_SOL_VL       "T-SOL-VL"
#define TZ_SP_R2        "T-SP-R2"
#define TZ_SP_KO        "T-SP-KO"

/* Laufzeitzustand der zweikreisigen Solaranlage (Kollektorkreis & Speicherladekreis) */
typedef struct {
    bool kol_pump_on;
    bool hk_pump_on;
    bool fg_valve_on;
    bool excess_active;
    float kol_pwm;
    float hk_pwm;
} SolarController;

/* Hardware-Schnittstellen und 1-Sekunden-Regelungsfunktion für die Solarthermie */
void hw_set_sol_kol_pwm(float duty);
void hw_set_sol_hk_pwm(float duty);
void hw_set_sol_fg_valve(bool on);

void solar_init(SolarController *sc);
void solar_update_1s(SolarController *sc, const SystemConfig *cfg,
                     float t_koll, float t_sol_vl, float t_sp_r2, float t_sp_ko);
#endif
