#ifndef HEAT_SOURCES_H
#define HEAT_SOURCES_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

// Regel- und Plausibilitaetskonstanten Waermequellen
#define WQ_SENS_MIN_C           -25.0f
#define WQ1_SENS_MAX_C          125.0f
#define WQ1_START_SP_DIFF_K     2.0f    // Min. Übertemperatur über SP-R2 zum Start
#define WQ1_RAMP_DIFF_START_K   18.0f   // Scan S. 16: Diff 18K (78°C) -> Pmin 50%
#define WQ1_RAMP_DIFF_END_K     23.0f   // Scan S. 16: Diff 23K (83°C) -> Pmax 100%
#define WQ_EXCESS_PUMP_DUTY     1.00f   // Pumpe auf 100% bei Überschuss

#define WQ2_WW_ON_DIFF_K        5.0f    // WP-Anforderung WW unter Soll + 5K
#define WQ2_WW_OFF_DIFF_K       8.0f    // WP-Abschaltung WW über Soll + 8K
#define WQ2_HG_MIN_ACTIVE_C     20.0f   // Schwelle für aktiven Heizkreis
#define WQ2_HG_ON_DIFF_K        3.0f    // WP-Anforderung Heizung
#define WQ2_HG_OFF_DIFF_K       6.0f    // WP-Abschaltung Heizung
#define WQ2_PUMP_DUTY           1.00f   // WP-Ladepumpe konstant 100%

/* Linux GPIO-Line-Namen für Pumpen, Freigabeventile und Anforderungsrelais der Wärmequellen */
#define LINE_WQ1_RLA_P  "WQ1-RLA-P"
#define LINE_WQ1_FG_V   "WQ1-FG-V"
#define LINE_WQ1_P      "WQ1-P"
#define LINE_WQ1_AF     "WQ1-AF"
#define LINE_WQ2_RLA_P  "WQ2-RLA-P"
#define LINE_WQ2_FG_V   "WQ2-FG-V"
#define LINE_WQ2_P      "WQ2-P"
#define LINE_WQ2_AF     "WQ2-AF"

/* Thermal-Zone-Namen für Vor-/Rücklauf der Wärmequellen und Pufferspeicher-Zonen */
#define TZ_WQ1_VL       "T-WQ1-VL"
#define TZ_WQ1_RL       "T-WQ1-RL"
#define TZ_WQ2_VL       "T-WQ2-VL"
#define TZ_WQ2_RL       "T-WQ2-RL"
#define TZ_SP_KO        "T-SP-KO"
#define TZ_SP_R1        "T-SP-R1"

/* Laufzeitzustand von Holzvergaser (WQ1, Vorrang) und Wärmepumpe (WQ2, Backup) */
typedef struct {
    bool wq1_active, wq1_fg_valve, wq1_excess, wq1_af;
    float wq1_pump_pwm;
    uint32_t wq1_lock_timer_s;

    bool wq2_request, wq2_fg_valve;
    float wq2_rla_pwm, wq2_pump_pwm;
    bool any_wq_active;
} HeatSourceController;

/* Hardware-Schnittstellen und 1-Sekunden-Regelungsfunktion für die Wärmequellen */
void hw_set_wq1_outputs(float rla_pwm, float pump_pwm, bool fg_valve, bool af);
void hw_set_wq2_outputs(float rla_pwm, float pump_pwm, bool fg_valve, bool af);

void wq_init(HeatSourceController *wq);
void wq_update_1s(HeatSourceController *wq, const SystemConfig *cfg,
                  float t_wq1_vl, float t_sp_ko, float t_sp_ku, bool t_sp_ku_valid,
                  float t_sp_r1, bool t_sp_r1_valid, float t_sp_r2,
                  float t_ww_soll, float max_hg_vl_soll);
bool wq1_af_should_request(const SystemConfig *cfg, int weekday, int minute_of_day,
                           float t_sp_ku, bool t_sp_ku_valid,
                           float t_sp_r1, bool t_sp_r1_valid);
#endif
