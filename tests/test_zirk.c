#include "fws_control.h"

#include <assert.h>
#include <stdbool.h>

static bool pump_state;

void hw_set_pump_zr(bool on) {
    pump_state = on;
}

static void start_zirk(ZirkController *zc, const SystemConfig *cfg) {
    zc->state = ZIRK_TAP_DETECT;
    zc->tap_timer_ms = 1000;
    bool on = zirk_update_10ms(zc, cfg, 0.0f,
                               60.0f, true, 25.0f, true, 45.0f);
    assert(on);
    assert(zc->state == ZIRK_RUNNING);
    assert(pump_state);
}

int main(void) {
    SystemConfig cfg;
    config_set_defaults(&cfg);

    ZirkController zc;
    zirk_init(&zc);
    start_zirk(&zc, &cfg);

    /* Ein ausreichend warmer Puffer hält den Lauf aufrecht. */
    bool on = zirk_update_10ms(&zc, &cfg, 0.0f,
                               46.0f, true, 25.0f, true, 45.0f);
    assert(on);
    assert(zc.state == ZIRK_RUNNING);
    assert(pump_state);

    /* Bei oder unter Solltemperatur ist keine Zirkulations-Nachheizung mehr sinnvoll. */
    on = zirk_update_10ms(&zc, &cfg, 0.0f,
                          45.0f, true, 25.0f, true, 45.0f);
    assert(!on);
    assert(zc.state == ZIRK_COOLDOWN);
    assert(!pump_state);
    assert(zc.state_timer_s == cfg.zirk_cooldown_s);

    /* Auch ein weiteres Absinken unter den Sollwert stoppt einen neuen Lauf. */
    zirk_init(&zc);
    start_zirk(&zc, &cfg);
    on = zirk_update_10ms(&zc, &cfg, 0.0f,
                          40.0f, true, 25.0f, true, 45.0f);
    assert(!on);
    assert(zc.state == ZIRK_COOLDOWN);
    assert(!pump_state);

    return 0;
}
