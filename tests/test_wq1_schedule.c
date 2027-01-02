#include "heat_sources.h"
#include <assert.h>

void hw_set_wq1_outputs(float rla_pwm, float pump_pwm, bool fg_valve, bool af) {
    (void)rla_pwm;
    (void)pump_pwm;
    (void)fg_valve;
    (void)af;
}

void hw_set_wq2_outputs(float rla_pwm, float pump_pwm, bool fg_valve, bool af) {
    (void)rla_pwm;
    (void)pump_pwm;
    (void)fg_valve;
    (void)af;
}

int main(void) {
    SystemConfig cfg;
    config_set_defaults(&cfg);

    assert(cfg.wq1_min_ku == 40.0f);
    assert(cfg.wq1_min_ko == 40.0f);
    assert(cfg.wq2_min_ku == 40.0f);
    assert(cfg.wq2_min_ko == 40.0f);
    assert(config_wq1_window_active(&cfg, 0, 5 * 60));
    assert(config_wq1_window_active(&cfg, 4, 20 * 60 + 59));
    assert(!config_wq1_window_active(&cfg, 0, 21 * 60));
    assert(config_wq1_window_active(&cfg, 5, 5 * 60));
    assert(!config_wq1_window_active(&cfg, 6, 21 * 60));
    assert(!config_wq1_window_active(&cfg, 7, 12 * 60));

    cfg.sched_wq1[0] = (TimeWindow){.on = {22, 0}, .off = {2, 0}};
    cfg.sched_wq1[1] = (TimeWindow){.on = {23, 0}, .off = {3, 0}};
    assert(config_wq1_window_active(&cfg, 0, 1 * 60));
    assert(config_wq1_window_active(&cfg, 6, 2 * 60 + 59));
    assert(!config_wq1_window_active(&cfg, 6, 3 * 60));
    assert(config_wq1_window_active(&cfg, 5, 23 * 60));
    cfg.sched_wq1[1] = (TimeWindow){.on = {8, 0}, .off = {8, 0}};
    assert(config_wq1_window_active(&cfg, 5, 1 * 60));

    cfg.sched_wq1[0] = (TimeWindow){.on = {8, 0}, .off = {8, 0}};
    assert(!config_wq1_window_active(&cfg, 1, 8 * 60));

    cfg.sched_wq1[0] = (TimeWindow){.on = {5, 0}, .off = {21, 0}};
    assert(wq1_af_should_request(&cfg, 0, 12 * 60, 39.9f, true, 45.0f, true));
    assert(wq1_af_should_request(&cfg, 0, 12 * 60, 45.0f, true, 39.9f, true));
    assert(!wq1_af_should_request(&cfg, 0, 12 * 60, 40.0f, true, 40.0f, true));
    assert(!wq1_af_should_request(&cfg, 0, 12 * 60, 39.0f, false, 40.0f, true));
    assert(!wq1_af_should_request(&cfg, 0, 12 * 60, 40.0f, true, 39.0f, false));
    assert(!wq1_af_should_request(&cfg, 0, 21 * 60, 20.0f, true, 20.0f, true));
    return 0;
}
