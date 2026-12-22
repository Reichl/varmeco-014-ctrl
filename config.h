#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <stdbool.h>

#define CONFIG_FILE      "/var/lib/varmeco_ctrl/system_config.bin"
#define CONFIG_TMP_FILE  "/var/lib/varmeco_ctrl/system_config.tmp"
#define CONFIG_MAGIC     0x564D4332 // "VMC2"

#define SCHEDULE_SLOTS   5          // 5 wählbare Tageszeiten pro Tag
#define HG_SLOT_OFF      -100.0f    // Sonderwert im Wochenprogramm: Heizkreis AUS

typedef struct {
    uint8_t hour;        // 0..23 (24 = deaktiviert)
    uint8_t minute;      // 0, 15, 30, 45
    float   value;       // FWE: Solltemp (°C) | HG: Korrektur (K) oder HG_SLOT_OFF
} TimeSlot;

typedef struct {
    // 1. Frischwasser & Zirkulation
    float    fwe_t_soll_default;
    float    fwe_max_temp;
    float    zirk_stop_hyst_k;
    uint16_t zirk_run_time_s;
    uint16_t zirk_cooldown_s;

    // 2. Heizkreis 1 (HG1)
    bool  hg1_enabled;
    float hg1_slope;
    float hg1_parallel;
    float hg1_min_vl;
    float hg1_max_vl;
    float hg1_summer_off;

    // 3. Heizkreis 2 (HG2)
    bool  hg2_enabled;
    float hg2_slope;
    float hg2_parallel;
    float hg2_min_vl;
    float hg2_max_vl;
    float hg2_summer_off;

    // 4. Solar
    float sol_dt_on;
    float sol_dt_off;
    float sol_max_sp_ko;
    float sol_koll_max;

    // 5. Wärmequellen (WQ1 Holzvergaser, WQ2 Wärmepumpe)
    float wq1_start_vl;
    float wq1_target_vl;
    float wq1_overheat;
    bool  wq2_enabled;
    bool  wq2_has_rla;

    // 6. Wochenprogramm (0 = Werktags Mo-Fr, 1 = Wochenende Sa-So)
    TimeSlot sched_fwe[2][SCHEDULE_SLOTS];
    TimeSlot sched_hg1[2][SCHEDULE_SLOTS];
    TimeSlot sched_hg2[2][SCHEDULE_SLOTS];
} SystemConfig;

void  config_set_defaults(SystemConfig *cfg);
bool  config_load(SystemConfig *cfg);
bool  config_save(const SystemConfig *cfg);

float config_get_active_fwe_soll(const SystemConfig *cfg);
float config_get_active_hg_shift(const SystemConfig *cfg, int hg_id);

#endif // CONFIG_H
