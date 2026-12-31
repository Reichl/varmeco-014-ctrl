#ifndef FWS_CONTROL_H
#define FWS_CONTROL_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"

// Konstanten fuer FWS-Vorsteuerung, NN-Normalisierung & Zirkulation
#define FWS_MIN_FLOW_L_MIN      0.25f    // Schwellwert Zapferkennung (L/min)
#define FWS_ZIRK_PWM_MIN        0.15f   // Mindestleistung Ladepumpe bei Zirkulation
#define FWS_ZIRK_PWM_MAX        0.45f   // Maximalleistung Ladepumpe bei Zirkulation
#define FWS_ZIRK_P_GAIN         0.03f   // P-Anteil Nachheizen Zirkulation
#define FWS_COLD_WATER_EST_C    12.0f   // Geschaetzte Kaltwassertemperatur fuer Vorsteuerung
#define FWS_PUFFER_MIN_BASE_C   15.0f   // Untere Referenztemperatur Puffer
#define FWS_PUFFER_MIN_DELTA_K  5.0f    // Mindest-Temperaturhub gegen Division durch 0
#define FWS_FF_SCALE_FACTOR     25.0f   // Hydraulischer Skalierungsfaktor Vorsteuerung
#define FWS_NN_LEARN_MIN_DIFF_K 3.0f    // Min. Puffer-Uebertemperatur fuer NN-Training
#define FWS_KP                  0.02f   // Rückführung: Pumpenanteil je K Abweichung
#define FWS_KI                  0.005f  // Rückführung: Zuwachs je K Abweichung und Sekunde
#define FWS_I_MIN               -0.30f  // Grenzen des aufsummierten Anteils
#define FWS_I_MAX               0.80f
#define FWS_PI_REF_DELTA_K      30.0f   // Bei heißerem Puffer wird die Rückführung entsprechend schwächer
#define FWS_WT_APPROACH_K       3.5f    // So nah kommt der Wärmetauscher an die Puffertemperatur heran
#define FWS_GAIN_REF_FLOW       3.0f    // Ab diesem Durchfluss (L/min) wirkt die Rückführung voll
#define FWS_GAIN_MIN            0.15f   // Untergrenze der Abschwächung bei kleinem Durchfluss
#define FWS_RISE_HOLD_K_S       0.2f    // Steigt die Temperatur schneller (K/s), wird nicht weiter aufsummiert
#define FWS_OVERSHOOT_OFF_K     3.0f    // So weit über Soll: Pumpe sofort aus
#define FWS_NN_MAX_RISE_K       10.0f    // Schneller Ruecklaufanstieg fuer Zirk-Stopp

/* Skalierungs- und Initialisierungsparameter für das neuronale Netz (Eingänge auf ~0..1 normiert) */
#define NN_INIT_WEIGHT_RANGE    0.2f
#define NN_NORM_TEMP_DIV        100.0f
#define NN_NORM_ERR_DIV         50.0f
#define NN_NORM_FLOW_DIV        30.0f
#define NN_NORM_DT_DIV          10.0f
#define NN_OUT_NEUTRAL          0.5f    // Neutraler Ausgangswert (entspricht 0.0 Korrektur auf Vorsteuerung)

/* Linux libgpiod Line-Namen laut Device Tree */
#define CONSUMER_NAME          "varmeco_ctrl"
#define LINE_PUMP_FW           "PUMP_FW"
#define LINE_PUMP_ZR           "PUMP_ZR"
#define LINE_VENT_FW           "VENT_FW"
#define LINE_KEY_ESC           "KEY_ESC"
#define LINE_KEY_ENTER         "KEY_ENTER"
#define LINE_KEY_UP            "KEY_UP"
#define LINE_KEY_DOWN          "KEY_DOWN"

/* Linux Thermal-Zone-Namen für die schnellen KTY-Sensoren der Frischwasserstation */
#define TZ_FWE_EIN             "T-FWE-Eintritt"
#define TZ_FWE_AUS             "T-FWE-Austritt"
#define TZ_FWE_ZIRK            "T-FWE-Zirk"
#define PPS_DEVICE_PATH        "/dev/pps0"

#define WEIGHTS_DIR            "/var/lib/varmeco_ctrl"
#define WEIGHTS_FILE           "/var/lib/varmeco_ctrl/fws_weights.bin"
#define WEIGHTS_TMP_FILE       "/var/lib/varmeco_ctrl/fws_weights.tmp"
#define MAGIC_NUMBER           0x564D4331

#define PPS_IMPULSES_PER_LITER 1000.0f

/* Topologie und Lernparameter des neuronalen FWS-Reglers */
#define INPUT_NODES            6
#define HIDDEN_NODES           10
#define LEARNING_RATE          0.015f
#define DEADTIME_STEPS         2       // Totzeitkompensation (2 Sekunden Verzögerung der Regelstrecke)

/* Zeit- und Temperaturschwellen für die Komfort-Zirkulation (Kurzzapf-Erkennung) */
#define ZIRK_TAP_MIN_MS        500
#define ZIRK_TAP_MAX_MS        4000
#define ZIRK_RUN_TIME_S        180
#define ZIRK_COOLDOWN_S        900
#define ZIRK_STOP_HYST_K       3.0f
#define ZIRK_MAX_RISE_K        5.0f

/* Bitmasken für die 4 Hardware-Bedientasten am Display */
enum { BTN_ESC = 1, BTN_ENTER = 2, BTN_UP = 4, BTN_DOWN = 8 };

/* Mehrschichtiges Perzeptron (6 -> 10 -> 1) zur adaptiven Korrektur der FWS-Pumpenleistung */
typedef struct {
    float w_ih[INPUT_NODES][HIDDEN_NODES];
    float b_h[HIDDEN_NODES];
    float w_ho[HIDDEN_NODES];
    float b_o;
    float hidden_out[HIDDEN_NODES];
    float final_out;
} NeuralNet;

/* Binär-Header zur Validierung der gespeicherten NN-Gewichte auf Flash */
typedef struct {
    uint32_t magic, input_nodes, hidden_nodes, train_steps, crc32;
} WeightsHeader;

/* Ringspeicher-Eintrag: speichert vergangene Netzzustände zur verzögerten Fehlerzuordnung */
typedef struct {
    float inputs[INPUT_NODES];
    float hidden_out[HIDDEN_NODES];
    float final_out;
    bool valid;
} HistoryStep;

/* Zustände der Komfort-Zirkulations-Steuerung */
typedef enum { ZIRK_IDLE, ZIRK_TAP_DETECT, ZIRK_RUNNING, ZIRK_COOLDOWN } ZirkState;

/* Laufzeitdaten der Zirkulationssteuerung */
typedef struct {
    ZirkState state;
    uint32_t tap_timer_ms, state_timer_s;
    bool pump_on;
    uint8_t sub_tick;
} ZirkController;

/* Laufzeitzustand des 2x20-Zeichen HD44780 LCD-Displays und der Menü-Navigation */
typedef struct {
    int fd;
    bool in_setup;
    int status_page;
    int menu_idx;
    int edit_stage;
    bool config_dirty;
    bool clock_set_error;
    bool backlight_on;
    uint32_t bl_timer_s;
    char last_screen[41];
} LcdDisplay;

/* Hardware-Schnittstellen für Zirkulationspumpe und Tastenabfrage */
void    hw_set_pump_zr(bool on);
uint8_t hw_read_keys(void);

/* Funktionen des neuronalen Netzes (Initialisierung, Inferenz, verzögertes Training, Persistenz) */
void  nn_init(NeuralNet *nn);
float nn_forward(NeuralNet *nn, float inputs[INPUT_NODES]);
void  nn_train_delayed(NeuralNet *nn, HistoryStep *past, float current_error);
bool  nn_save_weights(const NeuralNet *nn, uint32_t train_steps);
bool  nn_load_weights(NeuralNet *nn, uint32_t *train_steps);

/* Funktionen der Zirkulationssteuerung */
void zirk_init(ZirkController *zc);
void zirk_set_pump(ZirkController *zc, bool on);
bool zirk_update_10ms(ZirkController *zc, const SystemConfig *cfg, float flow_l_min,
                      float t_puffer, bool t_puffer_valid,
                      float t_fwe_zirk, bool t_fwe_zirk_valid, float t_soll);

/* Funktionen für LCD-Anzeige, Hintergrundbeleuchtung und Menüführung */
void lcd_init(LcdDisplay *lcd);
void lcd_cleanup(LcdDisplay *lcd);
void lcd_set_backlight(LcdDisplay *lcd, bool on);
void lcd_tick_1s(LcdDisplay *lcd, SystemConfig *cfg);
bool lcd_handle_keys(LcdDisplay *lcd, uint8_t pressed, SystemConfig *cfg);
void lcd_update_system(LcdDisplay *lcd, const SystemConfig *cfg, float t_soll, float t_ein, float t_aus, float t_zrk,
                       float flow, float fws_pwm, bool zirk_on, uint32_t nn_steps,
                       const SolarController *sol, float t_koll, float t_sp_ko, float t_sp_r2,
                       const HeatingCircuit *hg1, const HeatingCircuit *hg2, float t_aus_luft,
                       const HeatSourceController *wq, float t_wq1_vl);

#endif
