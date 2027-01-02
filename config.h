#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <stdbool.h>

/* Speicherpfade und Magic-Number zur Versionsprüfung der binären Konfigurationsdatei */
#define CONFIG_FILE      "/var/lib/varmeco_ctrl/system_config.bin"
#define CONFIG_TMP_FILE  "/var/lib/varmeco_ctrl/system_config.tmp"
#define CONFIG_MAGIC     0x564D4335 // "VMC5" (WQ1-AF-Zeitfenster und Mindesttemperaturen)

/* Konstanten für das Wochenprogramm (5 Schaltzeitpunkte pro Tag) */
#define SCHEDULE_SLOTS   5
#define HG_SLOT_OFF      -100.0f // Spezieller Sollwert: Heizkreis im Zeitfenster komplett abschalten

/* Handbetrieb-Modi für einzelne Ausgänge im Servicemenü (wie im Sandler-Menü S. 5) */
typedef enum {
    MAN_AUTO = 0,
    MAN_OFF  = 1,
    MAN_ON   = 2
} ManualMode;

// Index für Handbetrieb-Ausgänge
typedef enum {
    OUT_PUMP_FW = 0,
    OUT_PUMP_ZR,
    OUT_SOL_KOL_P,
    OUT_SOL_HK_P,
    OUT_SOL_FG_V,
    OUT_HG1_P,
    OUT_HG1_MI_UP,
    OUT_HG1_MI_DN,
    OUT_HG2_P,
    OUT_HG2_MI_UP,
    OUT_HG2_MI_DN,
    OUT_WQ1_P,
    OUT_WQ1_FG_V,
    OUT_WQ1_AF,
    OUT_WQ2_AF,
    OUT_WQ2_P,
    OUT_WQ2_FG_V,
    OUT_WQ2_RLA_P,
    OUT_VENT_FW,    // am Ende, damit die bisherigen Indizes gleich bleiben
    OUT_COUNT
} OutputChannel;

/* Einzelner Schaltzeitpunkt im Wochenprogramm (Stunde >= 24 bedeutet: Slot ist deaktiviert) */
typedef struct {
    uint8_t hour;
    uint8_t minute;
    float   value;
} TimeSlot;

typedef struct {
    uint8_t hour;
    uint8_t minute;
} ScheduleTime;

typedef struct {
    ScheduleTime on;
    ScheduleTime off;
} TimeWindow;

/* Zentrale Konfigurationsstruktur der gesamten Heizungs- und Frischwassersteuerung */
typedef struct {
    // 1. Fühler-Korrekturwerte in K (Sandler S. 4: z.B. TF01 = -1.5 K)
    float sensor_corr[18]; // Entspricht SensorId 0..17 aus hal_odroid.h

    // 2. Frischwasser & Zirkulation (Sandler S. 7-8)
    float    fwe_t_soll_default;
    float    fwe_max_temp;
    float    zirk_stop_hyst_k;    // Scan: 10.0 K unter TWW-Soll
    uint16_t zirk_run_time_s;
    uint16_t zirk_cooldown_s;

    // 3. Heizgruppe 1 (Sandler S. 9 & S. 27)
    bool  hg1_enabled;
    float hg1_slope;             // Scan: 0.3
    float hg1_parallel;          // Scan: 4.0 K
    float hg1_min_vl;            // Scan: 20.0 °C
    float hg1_max_vl;            // Scan: 40.0 °C
    float hg1_summer_off;        // Scan: 18.0 °C
    float hg1_pmin;              // Scan: 40% (0.40) bei Diff 3.0 K
    float hg1_pmax;              // Scan: 100% (1.00) bei Diff 10.0 K
    float hg1_mixer_gain;        // Scan: 1% pro 0.5 K

    // 4. Heizgruppe 2 (Sandler S. 10 & S. 27 - Wilo High Eff.)
    bool  hg2_enabled;
    float hg2_slope;             // Scan: 0.5
    float hg2_parallel;          // Scan: 5.0 K
    float hg2_min_vl;            // Scan: 30.0 °C
    float hg2_max_vl;            // Scan: 50.0 °C
    float hg2_summer_off;        // Scan: 15.0 °C
    float hg2_pmin;              // Scan: 100% (1.00) Wilo High Eff.
    float hg2_pmax;              // Scan: 100% (1.00)
    float hg2_mixer_gain;        // Scan: 1% pro 0.5 K

    // 5. Solar (Sandler S. 12-13)
    float sol_dt_on;             // Scan: 10.0 K
    float sol_dt_off;            // Scan: 6.0 K
    float sol_pmin;              // Scan: 20% (0.20) bei Diff 6.0 K
    float sol_pmax;              // Scan: 100% (1.00) bei Diff 12.0 K
    float sol_max_sp_ko;         // 85.0 °C
    float sol_excess_on;         // Scan: 90.0 °C
    float sol_excess_off;        // Scan: 87.0 °C

    // 6. Wärmequellen (Sandler S. 16-21: WQ1 = Holzvergaser, WQ2 = WP)
    float    wq1_btemp_min;      // Scan: 60.0 °C
    float    wq1_hyst;           // Scan: 5.0 K (Start Einspeisung ab 65°C)
    float    wq1_pmin;           // Scan: 50% (0.50) bei Diff 18.0 K (78°C)
    float    wq1_pmax;           // Scan: 100% (1.00) bei Diff 23.0 K (83°C)
    float    wq1_excess_on;      // Scan: 83.0 °C
    float    wq1_excess_off;     // Scan: 80.0 °C
    uint16_t wq1_lock_min;       // Scan: 60 min Sperrzeit nach Einspeisende
    float    wq1_min_ku;         // Mindesttemperatur Puffer-Kuppel für WQ1-AF
    float    wq1_reserviert;     // früher Mindesttemperatur R1; Platz bleibt, damit alte Dateien lesbar sind
    TimeWindow sched_wq1[2];     // WQ1-AF-Zeitfenster: Werktage, Wochenende
    bool     wq2_enabled;        // false (aktuell leer)
    bool     wq2_has_rla;

    // 7. Wochenprogramme (Mo-Fr, Sa-So)
    TimeSlot sched_fwe[2][SCHEDULE_SLOTS];
    TimeSlot sched_hg1[2][SCHEDULE_SLOTS];
    TimeSlot sched_hg2[2][SCHEDULE_SLOTS];

    // 8. Laufzeit-Handbetrieb (wird nicht dauerhaft gespeichert, startet immer in MAN_AUTO)
    uint8_t manual_mode[OUT_COUNT];

    // Neue Felder nur hier am Ende anhängen (config_load übernimmt ältere, kürzere Dateien)
    float    wq1_min_ko;         // Mindesttemperatur Puffer-Kopf für WQ1-AF
    float    wq2_min_ku;         // Mindesttemperatur Puffer-Kuppel für WQ2
    float    wq2_min_ko;         // Mindesttemperatur Puffer-Kopf für WQ2
} SystemConfig;

// --- WERKSEINSTELLUNGEN (DEFAULTS) ---
#define DEF_TF01_CORR_K          0.0f
#define DEF_FWE_SOLL_C           45.0f
#define DEF_FWE_MAX_C            60.0f
#define DEF_ZIRK_DIFF_OFF_K      10.0f
#define DEF_ZIRK_RUN_S           120
#define DEF_ZIRK_COOLDOWN_S      1800

#define DEF_HG1_SLOPE            0.3f
#define DEF_HG1_PARALLEL_K       4.0f
#define DEF_HG1_MIN_VL_C         20.0f
#define DEF_HG1_MAX_VL_C         40.0f
#define DEF_HG1_SUMMER_OFF_C     18.0f
#define DEF_HG1_PMIN             1.00f
#define DEF_HG1_PMAX             1.00f
#define DEF_HG1_MIXER_GAIN       1.0f

#define DEF_HG2_SLOPE            0.5f
#define DEF_HG2_PARALLEL_K       5.0f
#define DEF_HG2_MIN_VL_C         30.0f
#define DEF_HG2_MAX_VL_C         50.0f
#define DEF_HG2_SUMMER_OFF_C     15.0f
#define DEF_HG2_PMIN             1.00f
#define DEF_HG2_PMAX             1.00f
#define DEF_HG2_MIXER_GAIN       1.0f

#define DEF_SOL_DT_ON_K          10.0f
#define DEF_SOL_DT_OFF_K         6.0f
#define DEF_SOL_PMIN             0.20f
#define DEF_SOL_PMAX             1.00f
#define DEF_SOL_MAX_SP_KO_C      85.0f
#define DEF_SOL_EXCESS_ON_C      90.0f
#define DEF_SOL_EXCESS_OFF_C     87.0f

#define DEF_WQ1_BTEMP_MIN_C      60.0f
#define DEF_WQ1_HYST_K           5.0f
#define DEF_WQ1_PMIN             0.50f
#define DEF_WQ1_PMAX             1.00f
#define DEF_WQ1_EXCESS_ON_C      83.0f
#define DEF_WQ1_EXCESS_OFF_C     80.0f
#define DEF_WQ1_LOCK_MIN         60
#define DEF_WQ1_MIN_KU_C         40.0f
#define DEF_WQ1_MIN_KO_C         40.0f
#define DEF_WQ2_MIN_KU_C         40.0f
#define DEF_WQ2_MIN_KO_C         40.0f


/* Initialisierung sowie absturzsicheres Laden/Speichern der Systemkonfiguration */
void  config_set_defaults(SystemConfig *cfg);
bool  config_load(SystemConfig *cfg);
bool  config_save(const SystemConfig *cfg);

/* Ermittelt den aktuell gültigen Sollwert aus dem Wochenprogramm (Werktag / Wochenende) */
float config_get_active_fwe_soll(const SystemConfig *cfg);
float config_get_active_hg_shift(const SystemConfig *cfg, int hg_id);
/* Party-Modus: WW und HG1/HG2 ignorieren die Zeitprogramme und nehmen deren höchsten Wert.
 * Bewusst nicht in SystemConfig gespeichert: nach einem Neustart läuft die Anlage normal. */
#define PARTY_DEFAULT_H  12
#define PARTY_MAX_H      72
extern uint16_t g_party_hours;
void     party_set(bool on);          /* EIN startet die Zeit (g_party_hours) neu */
bool     party_active(void);
uint32_t party_remaining_s(void);

/* Kleinste Leistung der Frischwasserpumpe in Prozent (die anderen Pumpen bleiben bei 15 %).
 * Liegt in einer eigenen Datei, damit SystemConfig gleich bleibt und gespeicherte Einstellungen nicht verloren gehen. */
#define FW_PUMP_MIN_FILE     "/var/lib/varmeco_ctrl/fw_pump_min"
#define DEF_FW_PUMP_MIN_PCT  15
#define FW_PUMP_MIN_LOW_PCT  2
#define FW_PUMP_MIN_HIGH_PCT 30
extern uint16_t g_fw_pump_min_pct;

bool config_wq1_window_active(const SystemConfig *cfg, int weekday, int minute_of_day);

#endif // CONFIG_H
