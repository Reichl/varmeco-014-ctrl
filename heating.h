#ifndef HEATING_H
#define HEATING_H

#include <stdint.h>
#include <stdbool.h>

// Device-Tree Namen fuer Heizkreis 1 & 2
#define LINE_HG1_P            "HG1-P"       // TCA6424 (SSR)
#define LINE_HG2_P            "HG2-P"       // TCA6424 (SSR)
#define LINE_HG1_MI_DN        "HG1-MI-DN"   // PCF8574 (0x20) Mischer ZU (kälter)
#define LINE_HG1_MI_UP        "HG1-MI-UP"   // PCF8574 (0x20) Mischer AUF (wärmer)
#define LINE_HG2_MI_DN        "HG2-MI-DN"   // PCF8574 (0x20) Mischer ZU (kälter)
#define LINE_HG2_MI_UP        "HG2-MI-UP"   // PCF8574 (0x20) Mischer AUF (wärmer)

#define TZ_AUSSEN             "T-Aussen"
#define TZ_HG1_VL             "T-HG1-VL"
#define TZ_HG1_RL             "T-HG1-RL"
#define TZ_HG2_VL             "T-HG2-VL"
#define TZ_HG2_RL             "T-HG2-RL"

// Regelparameter
#define HG_MIXER_DEADBAND_K   1.0f    // Totzone +/- 1.0 K (Mischer steht still)
#define HG_FROST_PROTECT_C    3.0f    // Frostschutz-Schwelle Außentemperatur

typedef struct {
    int id;                 // 1 oder 2
    bool enabled;           // Heizbetrieb zugelassen
    float slope;            // Steigung (z.B. 0.6 FBH, 1.5 Heizkörper)
    float parallel_shift;   // Parallelverschiebung in K (0..20)
    float min_vl_temp;      // Minimale Vorlauftemperatur (z.B. 20°C)
    float max_vl_temp;      // Maximale Vorlauftemperatur (z.B. 45°C FBH, 65°C HK)
    float summer_cutoff_c;  // Sommerabschaltung (Standard 20.0°C)

    // Laufzeit-Zustände
    bool active;
    float target_vl;        // Aktuell berechnete Soll-Vorlauftemperatur
    float pump_pwm;         // 0.0 .. 1.0
    int mixer_dir;          // -1 = ZU (DN), 0 = STOPP, +1 = AUF (UP)
    int pulse_timer_s;      // Interner Timer für Puls-Pause-Mischerregelung
    int close_timer_s;      // Fährt Mischer beim Abschalten sicher zu
} HeatingCircuit;

// Hardware-Callbacks (werden in hal_odroid.c implementiert)
void hw_set_hg_pump_pwm(int id, float duty);
void hw_set_hg_mixer(int id, int dir); // -1 = DN, 0 = STOP, +1 = UP

// Heizkreis-Funktionen
void heating_init(HeatingCircuit *hc, int id, float slope, float parallel,
                  float min_t, float max_t, float summer_off);
void heating_update_1s(HeatingCircuit *hc, float t_aussen, float t_vl, float t_rl,
                       float shift_k, bool heat_excess);

#endif // HEATING_H
