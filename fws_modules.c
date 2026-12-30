#include "fws_control.h"
#include "sensor_limits.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>

/* Berechnet eine Standard-CRC32-Prüfsumme zur Absicherung der gespeicherten NN-Gewichte */
static uint32_t calc_crc32(const void *data, size_t len) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= bytes[i];
        for (int j = 0; j < 8; j++) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
    }
    return ~crc;
}

/* Sigmoid-Aktivierungsfunktion (0..1) und ihre Ableitung für das Backpropagation-Training */
static inline float sigmoid(float x) { return 1.0f / (1.0f + expf(-x)); }
static inline float sigmoid_deriv(float y) { return y * (1.0f - y); }

/* Initialisiert Gewichte mit kleinen Zufallswerten (-0.1 bis +0.1) und Biases mit 0.0 */
void nn_init(NeuralNet *nn) {
    srand(time(NULL));
    for (int i = 0; i < INPUT_NODES; i++) {
        for (int j = 0; j < HIDDEN_NODES; j++) {
            nn->w_ih[i][j] = ((float)rand() / RAND_MAX - 0.5f) * NN_INIT_WEIGHT_RANGE;
        }
    }
    for (int j = 0; j < HIDDEN_NODES; j++) {
        nn->b_h[j] = 0.0f;
        nn->w_ho[j] = ((float)rand() / RAND_MAX - 0.5f) * NN_INIT_WEIGHT_RANGE;
    }
    nn->b_o = 0.0f;
}

/* Vorwärtsdurchlauf (Inferenz): berechnet aus den 6 normierten Eingängen den Korrekturwert (0.0..1.0) */
float nn_forward(NeuralNet *nn, float inputs[INPUT_NODES]) {
    for (int j = 0; j < HIDDEN_NODES; j++) {
        float sum = nn->b_h[j];
        for (int i = 0; i < INPUT_NODES; i++) sum += inputs[i] * nn->w_ih[i][j];
        nn->hidden_out[j] = sigmoid(sum);
    }
    float out_sum = nn->b_o;
    for (int j = 0; j < HIDDEN_NODES; j++) out_sum += nn->hidden_out[j] * nn->w_ho[j];
    nn->final_out = sigmoid(out_sum);
    return nn->final_out;
}

/* Backpropagation mit Totzeitkompensation: passt Gewichte anhand des aktuellen Fehlers an vergangene Eingänge an */
void nn_train_delayed(NeuralNet *nn, HistoryStep *past, float current_error) {
    float output_delta = current_error * sigmoid_deriv(past->final_out);
    float hidden_deltas[HIDDEN_NODES];

    for (int j = 0; j < HIDDEN_NODES; j++) {
        hidden_deltas[j] = output_delta * nn->w_ho[j] * sigmoid_deriv(past->hidden_out[j]);
    }
    for (int j = 0; j < HIDDEN_NODES; j++) {
        nn->w_ho[j] += LEARNING_RATE * output_delta * past->hidden_out[j];
    }
    nn->b_o += LEARNING_RATE * output_delta;

    for (int i = 0; i < INPUT_NODES; i++) {
        for (int j = 0; j < HIDDEN_NODES; j++) {
            nn->w_ih[i][j] += LEARNING_RATE * hidden_deltas[j] * past->inputs[i];
        }
    }
    for (int j = 0; j < HIDDEN_NODES; j++) {
        nn->b_h[j] += LEARNING_RATE * hidden_deltas[j];
    }
}

/* Speichert die trainierten NN-Gewichte atomar (.tmp -> fsync -> rename) auf Flash */
bool nn_save_weights(const NeuralNet *nn, uint32_t train_steps) {
    mkdir(WEIGHTS_DIR, 0755);
    FILE *fp = fopen(WEIGHTS_TMP_FILE, "wb");
    if (!fp) return false;

    WeightsHeader hdr = { MAGIC_NUMBER, INPUT_NODES, HIDDEN_NODES, train_steps, calc_crc32(nn, sizeof(NeuralNet)) };
    bool ok = (fwrite(&hdr, sizeof(WeightsHeader), 1, fp) == 1) && (fwrite(nn, sizeof(NeuralNet), 1, fp) == 1);
    if (ok) { fflush(fp); fsync(fileno(fp)); }
    fclose(fp);

    if (!ok) { unlink(WEIGHTS_TMP_FILE); return false; }
    return (rename(WEIGHTS_TMP_FILE, WEIGHTS_FILE) == 0);
}

/* Lädt gespeicherte NN-Gewichte nach Prüfung von Magic-Number, Knotenanzahl und CRC32 */
bool nn_load_weights(NeuralNet *nn, uint32_t *train_steps) {
    FILE *fp = fopen(WEIGHTS_FILE, "rb");
    if (!fp) return false;

    WeightsHeader hdr;
    NeuralNet temp_nn;
    if (fread(&hdr, sizeof(WeightsHeader), 1, fp) != 1 || hdr.magic != MAGIC_NUMBER ||
        hdr.input_nodes != INPUT_NODES || hdr.hidden_nodes != HIDDEN_NODES ||
        fread(&temp_nn, sizeof(NeuralNet), 1, fp) != 1 ||
        calc_crc32(&temp_nn, sizeof(NeuralNet)) != hdr.crc32) {
        fclose(fp);
        return false;
    }
    fclose(fp);
    memcpy(nn, &temp_nn, sizeof(NeuralNet));
    if (train_steps) *train_steps = hdr.train_steps;
    return true;
}

/* Initialisiert die Zirkulationssteuerung im Ruhezustand (Pumpe AUS) */
void zirk_init(ZirkController *zc) {
    memset(zc, 0, sizeof(ZirkController));
    zc->state = ZIRK_IDLE;
    hw_set_pump_zr(false);
}

/* Schaltet die Zirkulationspumpe nur bei echter Zustandsänderung (vermeidet unnötige I2C-Zugriffe) */
void zirk_set_pump(ZirkController *zc, bool on) {
    if (zc->pump_on != on) {
        hw_set_pump_zr(on);
        zc->pump_on = on;
    }
}

/* 10ms-Zustandsmaschine zur Komfort-Zirkulation über kurzes Anzapfen (0,5 s bis 4,0 s) */
bool zirk_update_10ms(ZirkController *zc, const SystemConfig *cfg,
                      float flow_l_min, float t_puffer, bool t_puffer_valid,
                      float t_fwe_zirk, bool t_fwe_zirk_valid, float t_soll) {
    bool tick_1s = (++zc->sub_tick >= 100);
    if (tick_1s) {
        zc->sub_tick = 0;
    }

    bool is_flowing = (flow_l_min > FWS_MIN_FLOW_L_MIN);

    switch (zc->state) {
        /* Ruhezustand: wartet auf Beginn einer Wasserentnahme */
        case ZIRK_IDLE:
            zirk_set_pump(zc, false);
            if (is_flowing) { zc->tap_timer_ms = 10; zc->state = ZIRK_TAP_DETECT; }
            break;

        /* Zapferkennung: kurzes Antippen startet Zirkulation, langes Zapfen aktiviert direkt die Sperrzeit */
        case ZIRK_TAP_DETECT:
            if (is_flowing) {
                zc->tap_timer_ms += 10;
                if (zc->tap_timer_ms > ZIRK_TAP_MAX_MS) {
                    zc->state = ZIRK_COOLDOWN;
                    zc->state_timer_s = cfg->zirk_cooldown_s;
                }
            } else {
                if (t_puffer_valid && t_fwe_zirk_valid &&
                    sensor_temp_ok(t_fwe_zirk) && sensor_temp_ok(t_puffer) &&
                    zc->tap_timer_ms >= ZIRK_TAP_MIN_MS && zc->tap_timer_ms <= ZIRK_TAP_MAX_MS &&
                    t_fwe_zirk < (t_soll - cfg->zirk_stop_hyst_k) && t_puffer > t_soll) {
                    zc->state = ZIRK_RUNNING;
                    zc->state_timer_s = cfg->zirk_run_time_s;
                    zirk_set_pump(zc, true);
                } else {
                    zc->state = ZIRK_IDLE;
                }
            }
            break;

        /* Zirkulation aktiv: läuft bis Zieltemperatur erreicht oder Laufzeit abgelaufen */
        case ZIRK_RUNNING:
            zirk_set_pump(zc, true);
            if (!t_puffer_valid || !t_fwe_zirk_valid ||
                !sensor_temp_ok(t_puffer) || !sensor_temp_ok(t_fwe_zirk) ||
                t_puffer <= t_soll ||
                (t_fwe_zirk >= (t_soll - cfg->zirk_stop_hyst_k))) {
                zirk_set_pump(zc, false);
                zc->state = ZIRK_COOLDOWN;
                zc->state_timer_s = cfg->zirk_cooldown_s;
                break;
            }
            if (tick_1s) {
                if (zc->state_timer_s > 0) {
                    zc->state_timer_s--;
                }
                if (zc->state_timer_s == 0) {
                    zirk_set_pump(zc, false);
                    zc->state = ZIRK_COOLDOWN;
                    zc->state_timer_s = cfg->zirk_cooldown_s;
                }
            }
            break;

        /* Sperrzeit nach Zirkulationslauf oder regulärem Zapfvorgang verhindert unnötiges Takten */
        case ZIRK_COOLDOWN:
            zirk_set_pump(zc, false);
            if (tick_1s) {
                if (zc->state_timer_s > 0) {
                    zc->state_timer_s--;
                }
                if (zc->state_timer_s == 0) {
                    zc->state = ZIRK_IDLE;
                }
            }
            break;
    }
    return (zc->state == ZIRK_RUNNING);
}
