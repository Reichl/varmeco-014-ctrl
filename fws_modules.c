#include "fws_control.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>

// ============================================================================
// CRC32 PRUEFSUMME
// ============================================================================
static uint32_t calc_crc32(const void *data, size_t len) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= bytes[i];
        for (int j = 0; j < 8; j++) {
            crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
        }
    }
    return ~crc;
}

// ============================================================================
// NEURONALES NETZ & PERSISTENZ
// ============================================================================
static inline float sigmoid(float x) { return 1.0f / (1.0f + expf(-x)); }
static inline float sigmoid_deriv(float y) { return y * (1.0f - y); }

void nn_init(NeuralNet *nn) {
    srand(time(NULL));
    for (int i = 0; i < INPUT_NODES; i++) {
        for (int j = 0; j < HIDDEN_NODES; j++) {
            nn->w_ih[i][j] = ((float)rand() / RAND_MAX - 0.5f) * 0.2f;
        }
    }
    for (int j = 0; j < HIDDEN_NODES; j++) {
        nn->b_h[j] = 0.0f;
        nn->w_ho[j] = ((float)rand() / RAND_MAX - 0.5f) * 0.2f;
    }
    nn->b_o = 0.0f;
}

float nn_forward(NeuralNet *nn, float inputs[INPUT_NODES]) {
    for (int j = 0; j < HIDDEN_NODES; j++) {
        float sum = nn->b_h[j];
        for (int i = 0; i < INPUT_NODES; i++) {
            sum += inputs[i] * nn->w_ih[i][j];
        }
        nn->hidden_out[j] = sigmoid(sum);
    }
    float out_sum = nn->b_o;
    for (int j = 0; j < HIDDEN_NODES; j++) {
        out_sum += nn->hidden_out[j] * nn->w_ho[j];
    }
    nn->final_out = sigmoid(out_sum);
    return nn->final_out;
}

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

bool nn_save_weights(const NeuralNet *nn, uint32_t train_steps) {
    mkdir(WEIGHTS_DIR, 0755);
    FILE *fp = fopen(WEIGHTS_TMP_FILE, "wb");
    if (!fp) {
        perror("[NN] Fehler beim Oeffnen der temporaeren Datei");
        return false;
    }

    WeightsHeader hdr = {
        .magic = MAGIC_NUMBER,
        .input_nodes = INPUT_NODES,
        .hidden_nodes = HIDDEN_NODES,
        .train_steps = train_steps,
        .crc32 = calc_crc32(nn, sizeof(NeuralNet))
    };

    bool ok = (fwrite(&hdr, sizeof(WeightsHeader), 1, fp) == 1) &&
              (fwrite(nn, sizeof(NeuralNet), 1, fp) == 1);

    if (ok) {
        fflush(fp);
        fsync(fileno(fp));
    }
    fclose(fp);

    if (!ok) {
        unlink(WEIGHTS_TMP_FILE);
        return false;
    }
    if (rename(WEIGHTS_TMP_FILE, WEIGHTS_FILE) != 0) {
        perror("[NN] Fehler beim Umbenennen");
        return false;
    }
    printf("[NN] Gewichte atomar gespeichert (Lernschritte: %u)\n", train_steps);
    return true;
}

bool nn_load_weights(NeuralNet *nn, uint32_t *train_steps) {
    FILE *fp = fopen(WEIGHTS_FILE, "rb");
    if (!fp) {
        printf("[NN] Keine gespeicherten Gewichte gefunden -> Starte frisch.\n");
        return false;
    }

    WeightsHeader hdr;
    if (fread(&hdr, sizeof(WeightsHeader), 1, fp) != 1 ||
        hdr.magic != MAGIC_NUMBER ||
        hdr.input_nodes != INPUT_NODES ||
        hdr.hidden_nodes != HIDDEN_NODES) {
        printf("[NN] Inkompatible Gewichtsdatei -> Starte frisch.\n");
        fclose(fp);
        return false;
    }

    NeuralNet temp_nn;
    if (fread(&temp_nn, sizeof(NeuralNet), 1, fp) != 1) {
        fclose(fp);
        return false;
    }
    fclose(fp);

    if (calc_crc32(&temp_nn, sizeof(NeuralNet)) != hdr.crc32) {
        printf("[NN] CRC-Fehler in Gewichtsdatei -> Starte frisch.\n");
        return false;
    }

    memcpy(nn, &temp_nn, sizeof(NeuralNet));
    if (train_steps) *train_steps = hdr.train_steps;
    printf("[NN] Gelernte Gewichte geladen (Lernschritte: %u)\n", hdr.train_steps);
    return true;
}

// ============================================================================
// ZIRKULATIONSPUMPEN-STEUERUNG
// ============================================================================
void zirk_init(ZirkController *zc) {
    memset(zc, 0, sizeof(ZirkController));
    zc->state = ZIRK_IDLE;
    zc->pump_on = false;
    hw_set_pump_zr(false);
}

void zirk_set_pump(ZirkController *zc, bool on) {
    if (zc->pump_on != on) {
        hw_set_pump_zr(on);
        zc->pump_on = on;
        printf("[ZIRK] PUMP_ZR %s\n", on ? "EIN" : "AUS");
    }
}

bool zirk_update_10ms(ZirkController *zc, float flow_l_min, float t_fwe_ein, float t_fwe_zirk, float t_soll) {
    static int sub_tick_10ms = 0;
    bool tick_1s = false;
    if (++sub_tick_10ms >= 100) {
        sub_tick_10ms = 0;
        tick_1s = true;
    }

    bool is_flowing = (flow_l_min > 0.5f);

    switch (zc->state) {
        case ZIRK_IDLE:
            zirk_set_pump(zc, false);
            if (is_flowing) {
                zc->tap_timer_ms = 10;
                zc->state = ZIRK_TAP_DETECT;
            }
            break;

        case ZIRK_TAP_DETECT:
            if (is_flowing) {
                zc->tap_timer_ms += 10;
                if (zc->tap_timer_ms > ZIRK_TAP_MAX_MS) {
                    zc->state = ZIRK_COOLDOWN;
                    zc->state_timer_s = ZIRK_COOLDOWN_S;
                }
            } else {
                if (zc->tap_timer_ms >= ZIRK_TAP_MIN_MS && zc->tap_timer_ms <= ZIRK_TAP_MAX_MS) {
                    if (t_fwe_zirk >= (t_soll - ZIRK_STOP_HYST_K)) {
                        printf("[ZIRK] Ruecklauf bereits warm (%.1f C) -> Kein Start.\n", t_fwe_zirk);
                        zc->state = ZIRK_IDLE;
                    } else if (t_fwe_ein > t_soll) {
                        printf("[ZIRK] Kurz-Zapfen (%u ms) -> Start bei T-Zirk=%.1f C\n", zc->tap_timer_ms, t_fwe_zirk);
                        zc->t_zirk_start = t_fwe_zirk;
                        zc->state = ZIRK_RUNNING;
                        zc->state_timer_s = ZIRK_RUN_TIME_S;
                        zirk_set_pump(zc, true);
                    } else {
                        printf("[ZIRK] Puffer zu kalt (%.1f C) -> Unterdrueckt.\n", t_fwe_ein);
                        zc->state = ZIRK_IDLE;
                    }
                } else {
                    zc->state = ZIRK_IDLE;
                }
            }
            break;

        case ZIRK_RUNNING:
            zirk_set_pump(zc, true);

            if (is_flowing) {
                printf("[ZIRK] Zapfvorgang erkannt -> Beende Zirkulation.\n");
                zirk_set_pump(zc, false);
                zc->state = ZIRK_COOLDOWN;
                zc->state_timer_s = ZIRK_COOLDOWN_S;
                break;
            }

            if ((t_fwe_zirk >= (t_soll - ZIRK_STOP_HYST_K)) ||
                ((t_fwe_zirk - zc->t_zirk_start) >= ZIRK_MAX_RISE_K)) {
                printf("[ZIRK] Warmwasser angekommen (T-Zirk=%.1f C) -> Stopp!\n", t_fwe_zirk);
                zirk_set_pump(zc, false);
                zc->state = ZIRK_COOLDOWN;
                zc->state_timer_s = ZIRK_COOLDOWN_S;
                break;
            }

            if (tick_1s) {
                if (zc->state_timer_s > 0) {
                    zc->state_timer_s--;
                } else {
                    printf("[ZIRK] Max-Laufzeit erreicht -> Stopp.\n");
                    zirk_set_pump(zc, false);
                    zc->state = ZIRK_COOLDOWN;
                    zc->state_timer_s = ZIRK_COOLDOWN_S;
                }
            }
            break;

        case ZIRK_COOLDOWN:
            zirk_set_pump(zc, false);
            if (tick_1s) {
                if (zc->state_timer_s > 0) {
                    zc->state_timer_s--;
                } else {
                    zc->state = ZIRK_IDLE;
                }
            }
            break;
    }

    return (zc->state == ZIRK_RUNNING);
}
