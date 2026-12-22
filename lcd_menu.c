#include "fws_control.h"
#include <stdio.h>

typedef enum { ITEM_FLOAT, ITEM_BOOL, ITEM_U16, ITEM_SLOT_FWE, ITEM_SLOT_HG } MenuItemType;
typedef struct { const char *label; MenuItemType type; void *ptr; float min_v, max_v, step; } MenuItem;

static int build_menu(SystemConfig *cfg, MenuItem *items, int max_items) {
    int n = 0;
    #define ADD_F(lbl, p, mn, mx, st) if(n<max_items) items[n++] = (MenuItem){lbl, ITEM_FLOAT, p, mn, mx, st}
    #define ADD_B(lbl, p)             if(n<max_items) items[n++] = (MenuItem){lbl, ITEM_BOOL,  p, 0, 1, 1}
    #define ADD_U(lbl, p, mn, mx, st) if(n<max_items) items[n++] = (MenuItem){lbl, ITEM_U16,   p, mn, mx, st}

    ADD_B("HG1 Freigabe",       &cfg->hg1_enabled);
    ADD_F("HG1 Steigung",       &cfg->hg1_slope,      0.1f, 3.0f, 0.1f);
    ADD_F("HG1 Parallel (K)",   &cfg->hg1_parallel, -10.0f, 30.0f, 0.5f);
    ADD_F("HG1 Min-VL (C)",     &cfg->hg1_min_vl,    15.0f, 45.0f, 1.0f);
    ADD_F("HG1 Max-VL (C)",     &cfg->hg1_max_vl,    25.0f, 75.0f, 1.0f);
    ADD_F("HG1 Sommer-Aus (C)", &cfg->hg1_summer_off,10.0f, 30.0f, 0.5f);

    ADD_B("HG2 Freigabe",       &cfg->hg2_enabled);
    ADD_F("HG2 Steigung",       &cfg->hg2_slope,      0.1f, 3.0f, 0.1f);
    ADD_F("HG2 Parallel (K)",   &cfg->hg2_parallel, -10.0f, 30.0f, 0.5f);
    ADD_F("HG2 Min-VL (C)",     &cfg->hg2_min_vl,    15.0f, 55.0f, 1.0f);
    ADD_F("HG2 Max-VL (C)",     &cfg->hg2_max_vl,    30.0f, 80.0f, 1.0f);
    ADD_F("HG2 Sommer-Aus (C)", &cfg->hg2_summer_off,10.0f, 30.0f, 0.5f);

    ADD_F("FWE Std-Soll (C)",   &cfg->fwe_t_soll_default, 30.0f, 60.0f, 0.5f);
    ADD_F("FWE Max-Schutz (C)", &cfg->fwe_max_temp,       50.0f, 70.0f, 1.0f);
    ADD_U("Zirk Laufzeit (s)",  &cfg->zirk_run_time_s,    30, 600, 15);
    ADD_F("Solar dT-Ein (K)",   &cfg->sol_dt_on,           3.0f, 20.0f, 0.5f);
    ADD_F("Solar dT-Aus (K)",   &cfg->sol_dt_off,          1.0f, 15.0f, 0.5f);
    ADD_F("Solar SP-Max (C)",   &cfg->sol_max_sp_ko,      60.0f, 95.0f, 1.0f);
    ADD_F("HV Start-VL (C)",    &cfg->wq1_start_vl,       50.0f, 75.0f, 1.0f);
    ADD_F("HV Ziel-VL (C)",     &cfg->wq1_target_vl,      65.0f, 88.0f, 1.0f);
    ADD_B("WQ2 (WP) Freigabe",  &cfg->wq2_enabled);

    static const char *snames[30] = {
        "FWE Mo-Fr Z1","FWE Mo-Fr Z2","FWE Mo-Fr Z3","FWE Mo-Fr Z4","FWE Mo-Fr Z5",
        "FWE Sa-So Z1","FWE Sa-So Z2","FWE Sa-So Z3","FWE Sa-So Z4","FWE Sa-So Z5",
        "HG1 Mo-Fr Z1","HG1 Mo-Fr Z2","HG1 Mo-Fr Z3","HG1 Mo-Fr Z4","HG1 Mo-Fr Z5",
        "HG1 Sa-So Z1","HG1 Sa-So Z2","HG1 Sa-So Z3","HG1 Sa-So Z4","HG1 Sa-So Z5",
        "HG2 Mo-Fr Z1","HG2 Mo-Fr Z2","HG2 Mo-Fr Z3","HG2 Mo-Fr Z4","HG2 Mo-Fr Z5",
        "HG2 Sa-So Z1","HG2 Sa-So Z2","HG2 Sa-So Z3","HG2 Sa-So Z4","HG2 Sa-So Z5"
    };
    for (int d = 0; d < 2; d++) for (int s = 0; s < 5; s++)
        if (n < max_items) items[n++] = (MenuItem){snames[d*5+s], ITEM_SLOT_FWE, &cfg->sched_fwe[d][s], 30.0f, 60.0f, 0.5f};
    for (int d = 0; d < 2; d++) for (int s = 0; s < 5; s++)
        if (n < max_items) items[n++] = (MenuItem){snames[10+d*5+s], ITEM_SLOT_HG, &cfg->sched_hg1[d][s], -15.0f, 10.0f, 0.5f};
    for (int d = 0; d < 2; d++) for (int s = 0; s < 5; s++)
        if (n < max_items) items[n++] = (MenuItem){snames[20+d*5+s], ITEM_SLOT_HG, &cfg->sched_hg2[d][s], -15.0f, 10.0f, 0.5f};
    return n;
}

void lcd_format_setup_line(const LcdDisplay *lcd, const SystemConfig *cfg, char *l1, char *l2) {
    MenuItem items[64];
    build_menu((SystemConfig*)cfg, items, 64);
    MenuItem *it = &items[lcd->menu_idx];
    snprintf(l1, 32, ">%-19.19s", it->label);

    if (it->type == ITEM_FLOAT) snprintf(l2, 32, " %c %6.1f           ", lcd->edit_stage ? '*' : ' ', *(float*)it->ptr);
    else if (it->type == ITEM_BOOL) snprintf(l2, 32, " %c %-4s             ", lcd->edit_stage ? '*' : ' ', *(bool*)it->ptr ? "EIN" : "AUS");
    else if (it->type == ITEM_U16) snprintf(l2, 32, " %c %5u            ", lcd->edit_stage ? '*' : ' ', *(uint16_t*)it->ptr);
    else {
        TimeSlot *ts = (TimeSlot*)it->ptr;
        char c1 = (lcd->edit_stage == 1) ? '*' : ' ', c2 = (lcd->edit_stage == 2) ? '*' : ' ';
        if (ts->hour >= 24) snprintf(l2, 32, " %c--:-- (Inaktiv)   ", c1);
        else if (it->type == ITEM_SLOT_HG && ts->value <= -99.0f) snprintf(l2, 32, " %c%02u:%02u -> %cHK AUS  ", c1, ts->hour, ts->minute, c2);
        else if (it->type == ITEM_SLOT_HG) snprintf(l2, 32, " %c%02u:%02u -> %c%+5.1f K ", c1, ts->hour, ts->minute, c2, ts->value);
        else snprintf(l2, 32, " %c%02u:%02u -> %c%5.1f C ", c1, ts->hour, ts->minute, c2, ts->value);
    }
}

bool lcd_handle_keys(LcdDisplay *lcd, uint8_t pressed, SystemConfig *cfg) {
    if (pressed == 0) return false;
    lcd_set_backlight(lcd, true);

    MenuItem items[64];
    int total = build_menu(cfg, items, 64);

    if (!lcd->in_setup) {
        if (pressed & BTN_DOWN)  lcd->status_page = (lcd->status_page + 1) % 5;
        if (pressed & BTN_UP)    lcd->status_page = (lcd->status_page + 4) % 5;
        if (pressed & BTN_ENTER) { lcd->in_setup = true; lcd->edit_stage = 0; }
        if (pressed & BTN_ESC)   lcd->status_page = 0;
        return true;
    }

    MenuItem *it = &items[lcd->menu_idx];
    int dir = (pressed & BTN_UP) ? 1 : ((pressed & BTN_DOWN) ? -1 : 0);

    if (lcd->edit_stage == 0) {
        if (dir != 0) lcd->menu_idx = (lcd->menu_idx + dir + total) % total;
        if (pressed & BTN_ENTER) lcd->edit_stage = 1;
        if (pressed & BTN_ESC) {
            if (lcd->config_dirty) { config_save(cfg); lcd->config_dirty = false; }
            lcd->in_setup = false;
        }
    } else {
        if (dir != 0) {
            lcd->config_dirty = true;
            if (it->type == ITEM_FLOAT) {
                float *v = (float*)it->ptr; *v += dir * it->step;
                if (*v < it->min_v) *v = it->min_v;
		if (*v > it->max_v) *v = it->max_v;
            } else if (it->type == ITEM_BOOL) *(bool*)it->ptr = !(*(bool*)it->ptr);
            else if (it->type == ITEM_U16) {
                int v = (int)(*(uint16_t*)it->ptr) + dir * (int)it->step;
                if (v < (int)it->min_v) v = (int)it->min_v;
		if (v > (int)it->max_v) v = (int)it->max_v;
                *(uint16_t*)it->ptr = (uint16_t)v;
            } else {
                TimeSlot *ts = (TimeSlot*)it->ptr;
                if (lcd->edit_stage == 1) {
                    int m = (ts->hour >= 24 ? 96 : ts->hour * 4 + ts->minute / 15) + dir;
                    if (m < 0) m = 96;
		    if (m > 96) m = 0;
                    ts->hour = m / 4; ts->minute = (m % 4) * 15;
                } else if (it->type == ITEM_SLOT_HG) {
                    if (ts->value <= -99.0f && dir > 0) ts->value = it->min_v;
                    else { ts->value += dir * it->step; if (ts->value < it->min_v) ts->value = HG_SLOT_OFF; }
                    if (ts->value > it->max_v) ts->value = it->max_v;
                } else {
                    ts->value += dir * it->step;
                    if (ts->value < it->min_v) ts->value = it->min_v;
		    if (ts->value > it->max_v) ts->value = it->max_v;
                }
            }
        }
        if (pressed & BTN_ENTER) {
            if ((it->type == ITEM_SLOT_FWE || it->type == ITEM_SLOT_HG) && lcd->edit_stage == 1 && ((TimeSlot*)it->ptr)->hour < 24)
                lcd->edit_stage = 2;
            else lcd->edit_stage = 0;
        }
        if (pressed & BTN_ESC) lcd->edit_stage = 0;
    }
    return true;
}
