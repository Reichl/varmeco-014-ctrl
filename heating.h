#ifndef HEATING_H
#define HEATING_H

#include <stdint.h>
#include <stdbool.h>

// Regel- und Plausibilitaetskonstanten Heizkreise
#define HG_AUSSEN_MIN_C         -45.0f
#define HG_AUSSEN_MAX_C         60.0f
#define HG_VL_SENS_MIN_C        -25.0f
#define HG_VL_SENS_MAX_C        100.0f
#define HG_SUMMER_HYST_K        1.0f
#define HG_MIXER_CLOSE_TIME_S   120
#define HG_HEATING_CURVE_BASE_C 20.0f   // Varmeco Referenzpunkt 20°C
#define HG_SPREAD_DEFAULT_K     5.0f    // Fallback bei fehlendem RL-Fühler
#define HG_SPREAD_PMIN_K        3.0f    // Spreizung für Pmin (Scan S. 9)
#define HG_SPREAD_PMAX_K        10.0f   // Spreizung für Pmax (Scan S. 9)
#define HG_MIXER_DEADBAND_K     0.8f    // Totzone Mischer (+/- 0.8 K)
#define HG_MIXER_CYCLE_S        10      // Zykluszeit Puls-Pause (10s)
#define HG_MIXER_MIN_PULSE_S    1.0f

/* Linux GPIO-Line- und Thermal-Zone-Namen für Pumpen, 3-Punkt-Mischer und Temperaturfühler */
#define LINE_HG1_P      "HG1-P"
#define LINE_HG2_P      "HG2-P"
#define LINE_HG1_MI_DN  "HG1-MI-DN"
#define LINE_HG1_MI_UP  "HG1-MI-UP"
#define LINE_HG2_MI_DN  "HG2-MI-DN"
#define LINE_HG2_MI_UP  "HG2-MI-UP"
#define TZ_AUSSEN       "T-Aussen"
#define TZ_HG1_VL       "T-HG1-VL"
#define TZ_HG1_RL       "T-HG1-RL"
#define TZ_HG2_VL       "T-HG2-VL"
#define TZ_HG2_RL       "T-HG2-RL"

/* Konfigurations- und Laufzeitdaten eines witterungsgeführten Heizkreises (HG1 / HG2) */
typedef struct {
    int id;
    bool enabled, active;
    float slope, parallel_shift, min_vl_temp, max_vl_temp, summer_cutoff_c;
    float pmin, pmax, mixer_gain;
    float target_vl, pump_pwm;
    int mixer_dir, pulse_timer_s, close_timer_s;
} HeatingCircuit;

/* Hardware-Schnittstellen und 1-Sekunden-Regelungsfunktion für einen Heizkreis */
void hw_set_hg_pump_pwm(int id, float duty);
void hw_set_hg_mixer(int id, int dir);

void heating_init(HeatingCircuit *hc, int id);
void heating_update_1s(HeatingCircuit *hc, float t_aussen, float t_vl, float t_rl,
                       float shift_k, bool heat_excess);
#endif
