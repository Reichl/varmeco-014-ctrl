#ifndef HEATING_H
#define HEATING_H

#include "sensor_limits.h"
#define HG_AUSSEN_ERSATZ_C     -15.0f  // Ersatzwert bei defektem oder zu kaltem Außenfühler (Frostschutz)
#include <stdint.h>
#include <stdbool.h>

// Regel- und Plausibilitaetskonstanten Heizkreise
#define HG_SUMMER_HYST_K        1.0f
#define HG_MIXER_CLOSE_TIME_S   120
#define HG_HEATING_CURVE_BASE_C 20.0f   // Varmeco Referenzpunkt 20°C
#define HG_SPREAD_DEFAULT_K     5.0f    // Fallback bei fehlendem RL-Fühler
#define HG_SPREAD_PMIN_K        3.0f    // Spreizung für Pmin (Scan S. 9)
#define HG_SPREAD_PMAX_K        10.0f   // Spreizung für Pmax (Scan S. 9)
#define HG_MIXER_DEADBAND_K     0.8f    // Totzone Mischer (+/- 0.8 K)
#define HG_MIXER_CYCLE_S        20      // alle 20 s neu stellen
#define HG_MIXER_KP_S_PER_K     0.5f    // Laufzeit (s) je K Änderung der Abweichung
#define HG_MIXER_TN_S           100.0f  // Nachstellzeit
#define HG_OVERTEMP_CLOSE_K     3.0f    // so weit über Max-VL: Mischer durchgehend zu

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
    bool vl_fault;
    bool mix_valid;              /* err_prev ist gültig */
    float err_prev, move_acc;    /* letzte Abweichung, noch nicht gestellte Laufzeit */
    int move_s;                  /* Laufzeit im aktuellen Zyklus, Vorzeichen = Richtung */
} HeatingCircuit;

/* Hardware-Schnittstellen und 1-Sekunden-Regelungsfunktion für einen Heizkreis */
void hw_set_hg_pump_pwm(int id, float duty);
void hw_set_hg_mixer(int id, int dir);

void heating_init(HeatingCircuit *hc, int id);
void heating_update_1s(HeatingCircuit *hc, float t_aussen, float t_vl, float t_rl,
                       float shift_k, bool heat_excess);
#endif
