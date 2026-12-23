#include "heating.h"
#include "config.h"
#include <string.h>
#include <math.h>

static inline float clampf(float v, float mn, float mx) { return v < mn ? mn : (v > mx ? mx : v); }

void heating_init(HeatingCircuit *hc, int id) {
    memset(hc, 0, sizeof(HeatingCircuit));
    hc->id = id;
    hw_set_hg_pump_pwm(id, 0.0f); hw_set_hg_mixer(id, 0);
}

void heating_update_1s(HeatingCircuit *hc, float t_aussen, float t_vl, float t_rl,
                       float shift_k, bool heat_excess) {
    if (t_aussen < HG_AUSSEN_MIN_C || t_aussen > HG_AUSSEN_MAX_C ||
        t_vl < HG_VL_SENS_MIN_C || t_vl > HG_VL_SENS_MAX_C) {
        hc->active = false; hc->pump_pwm = 0.0f; hc->mixer_dir = 0;
        hw_set_hg_pump_pwm(hc->id, 0.0f); hw_set_hg_mixer(hc->id, 0);
        return;
    }

    bool timer_off = (shift_k <= (HG_SLOT_OFF + 1.0f));
    if (!hc->enabled) hc->active = false;
    else if (heat_excess) hc->active = true;
    else if (timer_off) hc->active = false;
    else if (hc->active && t_aussen >= hc->summer_cutoff_c) hc->active = false;
    else if (!hc->active && t_aussen <= (hc->summer_cutoff_c - HG_SUMMER_HYST_K)) hc->active = true;

    if (!hc->active) {
        hc->target_vl = 0.0f; hc->pump_pwm = 0.0f;
        hw_set_hg_pump_pwm(hc->id, 0.0f);
        hc->mixer_dir = (hc->close_timer_s > 0) ? (--hc->close_timer_s, -1) : 0;
        hw_set_hg_mixer(hc->id, hc->mixer_dir);
        return;
    }

    hc->close_timer_s = HG_MIXER_CLOSE_TIME_S;
    if (heat_excess) {
        hc->target_vl = hc->max_vl_temp;
    } else {
        float raw_vl = (HG_HEATING_CURVE_BASE_C - t_aussen) * hc->slope + HG_HEATING_CURVE_BASE_C + hc->parallel_shift + shift_k;
        hc->target_vl = clampf(raw_vl, hc->min_vl_temp, hc->max_vl_temp);
    }

    float spread = (t_rl > HG_VL_SENS_MIN_C && t_rl < HG_VL_SENS_MAX_C) ? (hc->target_vl - t_rl) : HG_SPREAD_DEFAULT_K;
    float ratio = clampf((spread - HG_SPREAD_PMIN_K) / (HG_SPREAD_PMAX_K - HG_SPREAD_PMIN_K), 0.0f, 1.0f);
    hc->pump_pwm = hc->pmin + ratio * (hc->pmax - hc->pmin);
    hw_set_hg_pump_pwm(hc->id, hc->pump_pwm);

    float err = hc->target_vl - t_vl;
    if (fabsf(err) <= HG_MIXER_DEADBAND_K) {
        hc->mixer_dir = 0; hc->pulse_timer_s = 0;
    } else {
        float pct = fabsf(err) * 2.0f * hc->mixer_gain;
        int pulse_s = (int)clampf(pct / (float)HG_MIXER_CYCLE_S, HG_MIXER_MIN_PULSE_S, (float)HG_MIXER_CYCLE_S);
        hc->mixer_dir = (hc->pulse_timer_s < pulse_s) ? ((err > 0.0f) ? 1 : -1) : 0;
        hc->pulse_timer_s = (hc->pulse_timer_s + 1) % HG_MIXER_CYCLE_S;
    }
    hw_set_hg_mixer(hc->id, hc->mixer_dir);
}
