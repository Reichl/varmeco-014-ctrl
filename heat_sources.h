#ifndef HEAT_SOURCES_H
#define HEAT_SOURCES_H

#include <stdint.h>
#include <stdbool.h>

// Device-Tree Namen fuer WQ1 (Holzvergaser) & WQ2 (Wärmepumpe)
#define LINE_WQ1_RLA_P        "WQ1-RLA-P"   // TCA6424 (SSR) Rücklaufanhebung WQ1
#define LINE_WQ1_FG_V         "WQ1-FG-V"    // TCA6424 (SSR) Freigabeventil WQ1
#define LINE_WQ1_P            "WQ1-P"       // TCA6424 (SSR) Ladepumpe WQ1
#define LINE_WQ1_AF           "WQ1-AF"      // PCF8574 (0x20) Anforderung (bei HV ungenutzt)

#define LINE_WQ2_RLA_P        "WQ2-RLA-P"   // TCA6424 (SSR) Rücklaufanhebung WQ2
#define LINE_WQ2_FG_V         "WQ2-FG-V"    // TCA6424 (SSR) Freigabeventil WQ2
#define LINE_WQ2_P            "WQ2-P"       // TCA6424 (SSR) Ladepumpe WQ2
#define LINE_WQ2_AF           "WQ2-AF"      // PCF8574 (0x20) Anforderung Wärmepumpe

#define TZ_WQ1_VL             "T-WQ1-VL"
#define TZ_WQ1_RL             "T-WQ1-RL"
#define TZ_WQ2_VL             "T-WQ2-VL"
#define TZ_WQ2_RL             "T-WQ2-RL"
#define TZ_SP_KO              "T-SP-KO"     // FWE-Bereich 1 (Kuppel)
#define TZ_SP_R1              "T-SP-R1"     // Reserve 1 (Heizung)

// Parameter Holzvergaser (WQ1)
#define WQ1_MIN_RL_TEMP_C     60.0f   // Mindestrücklauftemperatur Holzvergaser
#define WQ1_START_VL_C        65.0f   // Einschalttemperatur Speicherladung
#define WQ1_STOP_VL_C         52.0f   // Ausschalttemperatur Restwärme
#define WQ1_TARGET_VL_C       78.0f   // Soll-Ladetemperatur Holzvergaser
#define WQ1_OVERHEAT_C        88.0f   // Zwangskühlung Kessel
#define WQ1_POST_LOCK_S       1200    // 20 Min. Glutstock-Sperrzeit für WQ2

typedef struct {
    // WQ1 (Holzvergaser - nicht schaltbar)
    bool wq1_active;
    float wq1_rla_pwm;
    float wq1_pump_pwm;
    bool wq1_fg_valve;
    uint32_t wq1_lock_timer_s;

    // WQ2 (Wärmepumpe - schaltbar, aktuell deaktiviert)
    bool wq2_enabled;         // false = leer/deaktiviert, true = aktiv
    bool wq2_has_rla;         // false = WP hat eigene RLA
    bool wq2_request;         // WQ2-AF
    float wq2_rla_pwm;
    float wq2_pump_pwm;
    bool wq2_fg_valve;

    // Gesamtstatus (für Solar-Zieltemperaturregelung)
    bool any_wq_active;
    float active_target_temp;
} HeatSourceController;

// Hardware-Callbacks (werden in hal_odroid.c implementiert)
void hw_set_wq1_outputs(float rla_pwm, float pump_pwm, bool fg_valve, bool af);
void hw_set_wq2_outputs(float rla_pwm, float pump_pwm, bool fg_valve, bool af);

// Steuerungsfunktionen
void wq_init(HeatSourceController *wq, bool wq2_enable, bool wq2_rla);
void wq_update_1s(HeatSourceController *wq,
                  float t_wq1_vl, float t_wq1_rl,
                  float t_wq2_vl, float t_wq2_rl,
                  float t_sp_ko, float t_sp_r1, float t_sp_r2,
                  float t_ww_soll, float max_hg_vl_soll);

#endif // HEAT_SOURCES_H
