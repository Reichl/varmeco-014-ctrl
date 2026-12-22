#include "heating.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static inline float clampf(float val, float min_v, float max_v) {
    if (val < min_v) return min_v;
    if (val > max_v) return max_v;
    return val;
}

void heating_init(HeatingCircuit *hc, int id, float slope, float parallel,
                  float min_t, float max_t, float summer_off) {
    memset(hc, 0, sizeof(HeatingCircuit));
    hc->id = id;
    hc->enabled = true;
    hc->slope = slope;
    hc->parallel_shift = parallel;
    hc->min_vl_temp = min_t;
    hc->max_vl_temp = max_t;
    hc->summer_cutoff_c = summer_off;

    hw_set_hg_pump_pwm(id, 0.0f);
    hw_set_hg_mixer(id, 0);
}

void heating_update_1s(HeatingCircuit *hc, float t_aussen, float t_vl, float t_rl,
                       float shift_k, bool heat_excess) {
    // 1. Sensor-Plausibilität
    if (t_aussen < -45.0f || t_aussen > 60.0f || t_vl < -25.0f || t_vl > 100.0f) {
        hc->active = false; hc->pump_pwm = 0.0f; hc->mixer_dir = 0;
        hw_set_hg_pump_pwm(hc->id, 0.0f); hw_set_hg_mixer(hc->id, 0);
        return;
    }

    bool timer_off = (shift_k <= -99.0f); // Wochenprogramm steht auf "HK AUS"

    // 2. Heizbetrieb-Freigabe (ohne Frostschutz)
    if (!hc->enabled || timer_off) {
        hc->active = false;
    } else if (heat_excess) {
        hc->active = true;
    } else if (hc->active && t_aussen >= hc->summer_cutoff_c) {
        hc->active = false;
    } else if (!hc->active && t_aussen <= (hc->summer_cutoff_c - 1.0f)) {
        hc->active = true;
    }

    // 3. Wenn AUS -> Pumpe sofort aus, Mischer 120s zufahren, dann stromlos
    if (!hc->active) {
        hc->target_vl = 0.0f;
        hc->pump_pwm = 0.0f;
        hw_set_hg_pump_pwm(hc->id, 0.0f);
        if (hc->close_timer_s > 0) { hc->close_timer_s--; hc->mixer_dir = -1; }
        else { hc->mixer_dir = 0; }
        hw_set_hg_mixer(hc->id, hc->mixer_dir);
        return;
    }

    hc->close_timer_s = 120;

    // 4. Varmeco-Heizkurve + Wochenprogramm-Korrektur berechnen
    float raw_vl = (20.0f - t_aussen) * hc->slope + 20.0f + hc->parallel_shift + shift_k;
    if (heat_excess) raw_vl += 5.0f;
    hc->target_vl = clampf(raw_vl, hc->min_vl_temp, hc->max_vl_temp);

    // 5. Leistungsregelung Heizungspumpe (35% .. 100%)
    float spread = (t_rl > -25.0f && t_rl < 100.0f) ? fmaxf(t_vl - t_rl, 0.0f) : 5.0f;
    hc->pump_pwm = clampf(0.35f + spread * 0.05f, 0.35f, 1.0f);
    hw_set_hg_pump_pwm(hc->id, hc->pump_pwm);

    // 6. 3-Punkt-Mischerregelung
    float err = hc->target_vl - t_vl;
    if (fabsf(err) <= HG_MIXER_DEADBAND_K) {
        hc->mixer_dir = 0; hc->pulse_timer_s = 0;
    } else {
        int pulse_len = (int)clampf(fabsf(err), 1.0f, 6.0f);
        hc->mixer_dir = (hc->pulse_timer_s < pulse_len) ? ((err > 0.0f) ? 1 : -1) : 0;
        hc->pulse_timer_s = (hc->pulse_timer_s + 1) % 6;
    }
    hw_set_hg_mixer(hc->id, hc->mixer_dir);
}
