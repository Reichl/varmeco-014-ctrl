#ifndef FWS_CONTROL_H
#define FWS_CONTROL_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"

#define CONSUMER_NAME          "varmeco_ctrl"
#define LINE_PUMP_FW           "PUMP_FW"
#define LINE_PUMP_ZR           "PUMP_ZR"
#define LINE_VENT_FW           "VENT_FW"
#define LINE_KEY_ESC           "KEY_ESC"
#define LINE_KEY_ENTER         "KEY_ENTER"
#define LINE_KEY_UP            "KEY_UP"
#define LINE_KEY_DOWN          "KEY_DOWN"

#define TZ_FWE_EIN             "T-FWE-Eintritt"
#define TZ_FWE_AUS             "T-FWE-Austritt"
#define TZ_FWE_ZIRK            "T-FWE-Zirk"
#define PPS_DEVICE_PATH        "/dev/pps0"

#define WEIGHTS_DIR            "/var/lib/varmeco_ctrl"
#define WEIGHTS_FILE           "/var/lib/varmeco_ctrl/fws_weights.bin"
#define WEIGHTS_TMP_FILE       "/var/lib/varmeco_ctrl/fws_weights.tmp"
#define MAGIC_NUMBER           0x564D4331

#define DEFAULT_T_SOLL         45.0f
#define MAX_TEMP_LIMIT         65.0f
#define PPS_IMPULSES_PER_LITER 450.0f

#define INPUT_NODES            6
#define HIDDEN_NODES           10
#define LEARNING_RATE          0.015f
#define DEADTIME_STEPS         2

#define ZIRK_TAP_MIN_MS        500
#define ZIRK_TAP_MAX_MS        4000
#define ZIRK_RUN_TIME_S        180
#define ZIRK_COOLDOWN_S        900
#define ZIRK_STOP_HYST_K       3.0f
#define ZIRK_MAX_RISE_K        5.0f

enum { BTN_ESC = 1, BTN_ENTER = 2, BTN_UP = 4, BTN_DOWN = 8 };

typedef struct {
    float w_ih[INPUT_NODES][HIDDEN_NODES];
    float b_h[HIDDEN_NODES];
    float w_ho[HIDDEN_NODES];
    float b_o;
    float hidden_out[HIDDEN_NODES];
    float final_out;
} NeuralNet;

typedef struct {
    uint32_t magic, input_nodes, hidden_nodes, train_steps, crc32;
} WeightsHeader;

typedef struct {
    float inputs[INPUT_NODES];
    float hidden_out[HIDDEN_NODES];
    float final_out;
    bool valid;
} HistoryStep;

typedef enum { ZIRK_IDLE, ZIRK_TAP_DETECT, ZIRK_RUNNING, ZIRK_COOLDOWN } ZirkState;

typedef struct {
    ZirkState state;
    uint32_t tap_timer_ms, state_timer_s;
    float t_zirk_start;
    bool pump_on;
} ZirkController;

typedef struct {
    int fd;
    bool in_setup;
    int status_page;
    int menu_idx;
    int edit_stage;
    bool config_dirty;
    bool backlight_on;
    uint32_t bl_timer_s;
    char last_screen[41];
} LcdDisplay;

void    hw_set_pump_zr(bool on);
uint8_t hw_read_keys(void);

void  nn_init(NeuralNet *nn);
float nn_forward(NeuralNet *nn, float inputs[INPUT_NODES]);
void  nn_train_delayed(NeuralNet *nn, HistoryStep *past, float current_error);
bool  nn_save_weights(const NeuralNet *nn, uint32_t train_steps);
bool  nn_load_weights(NeuralNet *nn, uint32_t *train_steps);

void zirk_init(ZirkController *zc);
void zirk_set_pump(ZirkController *zc, bool on);
bool zirk_update_10ms(ZirkController *zc, float flow_l_min, float t_fwe_ein, float t_fwe_zirk, float t_soll);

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
