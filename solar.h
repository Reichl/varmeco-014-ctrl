#ifndef SOLAR_H
#define SOLAR_H

#include <stdint.h>
#include <stdbool.h>

// Device-Tree Namen fuer Solar
#define LINE_SOL_KOL_P        "SOL-KOL-P"   // Primärpumpe (Kollektorkreis) auf TCA6424
#define LINE_SOL_HK_P         "SOL-HK-P"    // Sekundärpumpe (Speicherladung) auf TCA6424
#define LINE_SOL_FG_V         "SOL-FG-V"    // Freigabeventil Solar auf PCF8574 (0x20)

#define TZ_SOL_KOLL           "T-SOL-Koll"
#define TZ_SOL_VL             "T-SOL-VL"
#define TZ_SP_R2              "T-SP-R2"
#define TZ_SP_KO              "T-SP-KO"

// Schaltparameter
#define SOL_DT_ON_K           8.0f    // Einschaltdifferenz Kollektor -> Speicher R2
#define SOL_DT_OFF_K          4.0f    // Ausschaltdifferenz Kollektor -> Speicher R2
#define SOL_SEC_MIN_DT_K      5.0f    // Mindest-Übertemperatur T-SOL-VL für Sekundärpumpe
#define SOL_MAX_STORAGE_C     85.0f   // Max. Speichertemperatur oben (T-SP-KO)
#define SOL_KOLL_STAGNATION_C 115.0f  // Kollektor-Überhitzungsschutz (Abschaltung)
#define SOL_KOLL_RESTART_C    105.0f  // Wiedereinschalten nach Überhitzung

typedef struct {
    bool kol_pump_on;
    bool hk_pump_on;
    bool fg_valve_on;
    bool overheated;
    float kol_pwm;         // 0.0 .. 1.0
    float hk_pwm;          // 0.0 .. 1.0
    uint32_t runtime_s;    // Betriebsstunden-Zähler in Sekunden
} SolarController;

// Hardware-Callbacks (werden in hal_odroid.c implementiert)
void hw_set_sol_kol_pwm(float duty);
void hw_set_sol_hk_pwm(float duty);
void hw_set_sol_fg_valve(bool on);

// Solar-Regelungsfunktionen
void solar_init(SolarController *sc);
void solar_update_1s(SolarController *sc, float t_koll, float t_sol_vl,
                     float t_sp_r2, float t_sp_ko, bool wq_active, float wq_target_temp);

#endif // SOLAR_H
