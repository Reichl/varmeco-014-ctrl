#include "fws_control.h"
#include "hal_odroid.h"
#include "clock_control.h"
#include <stdio.h>

/* Datentypen und Struktur für alle editierbaren Parameter im LCD-Servicemenü */
typedef enum { ITEM_FLOAT, ITEM_BOOL, ITEM_U16, ITEM_MAN, ITEM_SENSOR, ITEM_TIME, ITEM_CLOCK_FIELD, ITEM_SLOT_FWE, ITEM_SLOT_HG, ITEM_PARTY, ITEM_PARTY_H } MenuItemType;
typedef struct { const char *label; MenuItemType type; void *ptr; float min_v, max_v, step; SensorId sensor_id; } MenuItem;
#define MENU_ITEMS_MAX 112

/* Baut die flache Menüstruktur mit allen Anlagenparametern, Handbetrieb-Kanälen und Zeitprogrammen auf */
static int build_menu(SystemConfig *cfg, MenuItem *items, int max) {
    int n = 0;
    #define ADD_F(l,p,mn,mx,st) if(n<max) items[n++]=(MenuItem){l,ITEM_FLOAT,p,mn,mx,st,SENS_COUNT}
    #define ADD_B(l,p)          if(n<max) items[n++]=(MenuItem){l,ITEM_BOOL,p,0,1,1,SENS_COUNT}
    #define ADD_U(l,p,mn,mx,st) if(n<max) items[n++]=(MenuItem){l,ITEM_U16,p,mn,mx,st,SENS_COUNT}
    #define ADD_M(l,p)          if(n<max) items[n++]=(MenuItem){l,ITEM_MAN,p,0,2,1,SENS_COUNT}

    // 0. Party-Modus ganz vorne im Menü
    if (n < max) items[n++] = (MenuItem){"Party-Modus", ITEM_PARTY, NULL, 0, 1, 1, SENS_COUNT};
    if (n < max) items[n++] = (MenuItem){"Party Dauer (h)", ITEM_PARTY_H, &g_party_hours, 1, PARTY_MAX_H, 1, SENS_COUNT};

    // 1. Heizkurven & Kennlinien (Scan S. 9-10, 27)
    ADD_B("HG1 Freigabe", &cfg->hg1_enabled); ADD_F("HG1 Steigung", &cfg->hg1_slope, 0.1f, 3.0f, 0.1f);
    ADD_F("HG1 Parallel", &cfg->hg1_parallel, -10.0f, 30.0f, 0.5f); ADD_F("HG1 Min-VL", &cfg->hg1_min_vl, 15.0f, 45.0f, 1.0f);
    ADD_F("HG1 Max-VL", &cfg->hg1_max_vl, 25.0f, 75.0f, 1.0f); ADD_F("HG1 Sommer-Aus", &cfg->hg1_summer_off, 10.0f, 30.0f, 0.5f);
    ADD_F("HG1 Pmin (%)", &cfg->hg1_pmin, 0.2f, 1.0f, 0.05f); ADD_F("HG1 Mixer-Gain", &cfg->hg1_mixer_gain, 0.5f, 10.0f, 0.5f);

    ADD_B("HG2 Freigabe", &cfg->hg2_enabled); ADD_F("HG2 Steigung", &cfg->hg2_slope, 0.1f, 3.0f, 0.1f);
    ADD_F("HG2 Parallel", &cfg->hg2_parallel, -10.0f, 30.0f, 0.5f); ADD_F("HG2 Min-VL", &cfg->hg2_min_vl, 15.0f, 55.0f, 1.0f);
    ADD_F("HG2 Max-VL", &cfg->hg2_max_vl, 30.0f, 80.0f, 1.0f); ADD_F("HG2 Sommer-Aus", &cfg->hg2_summer_off, 10.0f, 30.0f, 0.5f);
    ADD_F("HG2 Pmin (%)", &cfg->hg2_pmin, 0.2f, 1.0f, 0.05f); ADD_F("HG2 Mixer-Gain", &cfg->hg2_mixer_gain, 0.5f, 10.0f, 0.5f);

    // 2. FWS, Solar & HV (Scan S. 7-21)
    ADD_F("FWE Std-Soll", &cfg->fwe_t_soll_default, 30.0f, 60.0f, 0.5f);
    ADD_U("FW Pumpe Min %", &g_fw_pump_min_pct, FW_PUMP_MIN_LOW_PCT, FW_PUMP_MIN_HIGH_PCT, 1);
    ADD_F("Zirk Diff-Aus", &cfg->zirk_stop_hyst_k, 2.0f, 15.0f, 0.5f);
    ADD_U("Zirk Lauf (s)", &cfg->zirk_run_time_s, 30, 600, 15);
    ADD_F("Solar dT-Ein", &cfg->sol_dt_on, 4.0f, 20.0f, 0.5f); ADD_F("Solar dT-Aus", &cfg->sol_dt_off, 2.0f, 15.0f, 0.5f);
    ADD_F("Solar Pmin (%)", &cfg->sol_pmin, 0.1f, 1.0f, 0.05f); ADD_F("Solar Ueber-Ein", &cfg->sol_excess_on, 75.0f, 105.0f, 1.0f);
    ADD_F("HV BTemp-Min", &cfg->wq1_btemp_min, 45.0f, 75.0f, 1.0f); ADD_F("HV Hysterese", &cfg->wq1_hyst, 2.0f, 15.0f, 1.0f);
    ADD_F("HV Pmin (%)", &cfg->wq1_pmin, 0.2f, 1.0f, 0.05f); ADD_F("HV Ueber-Ein", &cfg->wq1_excess_on, 75.0f, 92.0f, 1.0f);
    ADD_F("WQ1 min T-KU", &cfg->wq1_min_ku, 10.0f, 85.0f, 1.0f);
    ADD_F("WQ1 min T-KO", &cfg->wq1_min_ko, 10.0f, 85.0f, 1.0f);
    ADD_U("HV Sperre (min)", &cfg->wq1_lock_min, 0, 120, 5); ADD_B("WQ2 (WP) Frei", &cfg->wq2_enabled);
    ADD_F("WQ2 min T-KU", &cfg->wq2_min_ku, 10.0f, 85.0f, 1.0f);
    ADD_F("WQ2 min T-KO", &cfg->wq2_min_ko, 10.0f, 85.0f, 1.0f);

    // 3. Fühler-Korrektur fuer alle 18 Temperatursensoren
    static const char *sensor_names[SENS_COUNT] = {
        "TF06 FWE-Ein", "TF07 FWE-Aus", "T-FWE-Zirk",
        "TF01 WQ1-VL", "TF01 WQ1-RL", "TF02 WQ2-VL", "TF02 WQ2-RL",
        "TF HG1-VL", "TF HG1-RL", "TF HG2-VL", "TF HG2-RL",
        "TF Aussentemp", "TF09 Koll", "TF10 SOL-VL",
        "TF16 SP-KO", "TF17 SP-KU", "TF18 SP-R1", "TF19 SP-R2"
    };
    for (int i = 0; i < SENS_COUNT; i++) {
        if (n < max) items[n++] = (MenuItem){
            sensor_names[i], ITEM_SENSOR, &cfg->sensor_corr[i],
            -10.0f, 10.0f, 0.5f, (SensorId)i
        };
    }

    // 4. Handbetrieb Ausgänge (Scan S. 5-6)
    static const char *onames[OUT_COUNT] = {
        "Hand: PUMP_FW","Hand: PUMP_ZR","Hand: SOL-KOL-P","Hand: SOL-HK-P","Hand: SOL-FG-V",
        "Hand: HG1-P","Hand: HG1-MI-UP","Hand: HG1-MI-DN","Hand: HG2-P","Hand: HG2-MI-UP",
        "Hand: HG2-MI-DN","Hand: WQ1-P","Hand: WQ1-FG-V","Hand: WQ1-AF","Hand: WQ2-AF",
        "Hand: WQ2-P","Hand: WQ2-FG-V","Hand: WQ2-RLA-P","Hand: VENT-FW"
    };
    for (int i = 0; i < OUT_COUNT; i++) ADD_M(onames[i], &cfg->manual_mode[i]);

    // 5. Wochenprogramme (30 Slots)
    static const char *snames[30] = {
        "FWE WT Z1","FWE WT Z2","FWE WT Z3","FWE WT Z4","FWE WT Z5","FWE WE Z1","FWE WE Z2","FWE WE Z3","FWE WE Z4","FWE WE Z5",
        "HG1 WT Z1","HG1 WT Z2","HG1 WT Z3","HG1 WT Z4","HG1 WT Z5","HG1 WE Z1","HG1 WE Z2","HG1 WE Z3","HG1 WE Z4","HG1 WE Z5",
        "HG2 WT Z1","HG2 WT Z2","HG2 WT Z3","HG2 WT Z4","HG2 WT Z5","HG2 WE Z1","HG2 WE Z2","HG2 WE Z3","HG2 WE Z4","HG2 WE Z5"
    };
    for (int d=0;d<2;d++) for (int s=0;s<5;s++) if(n<max) items[n++]=(MenuItem){snames[d*5+s],ITEM_SLOT_FWE,&cfg->sched_fwe[d][s],30.0f,60.0f,0.5f,SENS_COUNT};
    for (int d=0;d<2;d++) for (int s=0;s<5;s++) if(n<max) items[n++]=(MenuItem){snames[10+d*5+s],ITEM_SLOT_HG,&cfg->sched_hg1[d][s],-15.0f,10.0f,0.5f,SENS_COUNT};
    for (int d=0;d<2;d++) for (int s=0;s<5;s++) if(n<max) items[n++]=(MenuItem){snames[20+d*5+s],ITEM_SLOT_HG,&cfg->sched_hg2[d][s],-15.0f,10.0f,0.5f,SENS_COUNT};
    static const char *wq1_time_names[2][2] = {
        {"WQ1 WT Ein", "WQ1 WT Aus"},
        {"WQ1 WE Ein", "WQ1 WE Aus"}
    };
    for (int d = 0; d < 2; d++) {
        if (n < max) items[n++] = (MenuItem){wq1_time_names[d][0], ITEM_TIME, &cfg->sched_wq1[d].on, 0, 0, 0, SENS_COUNT};
        if (n < max) items[n++] = (MenuItem){wq1_time_names[d][1], ITEM_TIME, &cfg->sched_wq1[d].off, 0, 0, 0, SENS_COUNT};
    }
    static const char *clock_field_names[] = {
        "Uhr Jahr", "Uhr Monat", "Uhr Tag", "Uhr Stunde", "Uhr Minute"
    };
    for (int field = CLOCK_FIELD_YEAR; field <= CLOCK_FIELD_MINUTE; field++) {
        if (n < max) items[n++] = (MenuItem){
            clock_field_names[field], ITEM_CLOCK_FIELD, NULL, (float)field, 0, 0, SENS_COUNT
        };
    }
    return n;
}

/* Formatiert den aktuell gewählten Menüpunkt und dessen Wert (inkl. Bearbeitungs-Sternchen '*') für das 2x20-LCD */
void lcd_format_setup_line(const LcdDisplay *lcd, const SystemConfig *cfg, char *l1, char *l2) {
    MenuItem items[MENU_ITEMS_MAX]; build_menu((SystemConfig*)cfg, items, MENU_ITEMS_MAX);
    MenuItem *it = &items[lcd->menu_idx];
    snprintf(l1, 32, ">%-19.19s", it->label);
    char ed = lcd->edit_stage ? '*' : ' ';
    if (it->type == ITEM_PARTY) snprintf(l2, 32, " %c %-4s             ", ed, party_active() ? "EIN" : "AUS");
    else if (it->type == ITEM_PARTY_H) snprintf(l2, 32, " %c %5u h          ", ed, g_party_hours);
    else if (it->type == ITEM_SENSOR) {
        float corrected_temp = hal_get_temp(it->sensor_id);
        snprintf(l2, 32, " %c Corr %+5.1f I:%4.1fC ", ed, *(float*)it->ptr, corrected_temp);
    }
    else if (it->type == ITEM_FLOAT) snprintf(l2, 32, " %c %6.2f           ", ed, *(float*)it->ptr);
    else if (it->type == ITEM_BOOL) snprintf(l2, 32, " %c %-4s             ", ed, *(bool*)it->ptr ? "EIN" : "AUS");
    else if (it->type == ITEM_U16) snprintf(l2, 32, " %c %5u            ", ed, *(uint16_t*)it->ptr);
    else if (it->type == ITEM_TIME) {
        ScheduleTime *t = (ScheduleTime*)it->ptr;
        snprintf(l2, 32, " %c %02u:%02u             ", ed, (unsigned)t->hour, (unsigned)t->minute);
    }
    else if (it->type == ITEM_CLOCK_FIELD) {
        struct tm now;
        if (!clock_get_local_time(&now)) {
            snprintf(l2, 32, " Uhrzeit nicht lesbar ");
        } else {
            switch ((ClockField)(int)it->min_v) {
                case CLOCK_FIELD_YEAR: snprintf(l2, 32, " %c %04d              ", ed, now.tm_year + 1900); break;
                case CLOCK_FIELD_MONTH: snprintf(l2, 32, " %c %02d                ", ed, now.tm_mon + 1); break;
                case CLOCK_FIELD_DAY: snprintf(l2, 32, " %c %02d                ", ed, now.tm_mday); break;
                case CLOCK_FIELD_HOUR: snprintf(l2, 32, " %c %02d                ", ed, now.tm_hour); break;
                case CLOCK_FIELD_MINUTE: snprintf(l2, 32, " %c %02d                ", ed, now.tm_min); break;
            }
        }
    }
    else if (it->type == ITEM_MAN) {
        const char *mstr[3] = {"AUTO", "AUS ", "EIN "};
        snprintf(l2, 32, " %c %-4s             ", ed, mstr[(*(uint8_t*)it->ptr) % 3]);
    } else {
        TimeSlot *ts = (TimeSlot*)it->ptr;
        char c1 = (lcd->edit_stage == 1) ? '*' : ' ', c2 = (lcd->edit_stage == 2) ? '*' : ' ';
        if (ts->hour >= 24) snprintf(l2, 32, " %c--:-- (Inaktiv)   ", c1);
        else if (it->type == ITEM_SLOT_HG && ts->value <= -99.0f) snprintf(l2, 32, " %c%02u:%02u -> %cHK AUS  ", c1, ts->hour, ts->minute, c2);
        else if (it->type == ITEM_SLOT_HG) snprintf(l2, 32, " %c%02u:%02u -> %c%+5.1f K ", c1, ts->hour, ts->minute, c2, ts->value);
        else snprintf(l2, 32, " %c%02u:%02u -> %c%5.1f C ", c1, ts->hour, ts->minute, c2, ts->value);
    }
}

/* Verarbeitet Tastendrücke (UP, DOWN, ENTER, ESC) für Statusseiten-Wechsel, Menünavigation und Werte-Editierung */
bool lcd_handle_keys(LcdDisplay *lcd, uint8_t pressed, SystemConfig *cfg) {
    if (pressed == 0) return false;
    lcd_set_backlight(lcd, true);
    MenuItem items[MENU_ITEMS_MAX]; int total = build_menu(cfg, items, MENU_ITEMS_MAX);

    /* 1. Status-Ansicht: zwischen den 5 Info-Seiten blättern oder per ENTER ins Setup wechseln */
    if (!lcd->in_setup) {
        if (pressed & BTN_DOWN) lcd->status_page = (lcd->status_page + 1) % 6;
        if (pressed & BTN_UP)   lcd->status_page = (lcd->status_page + 5) % 6;
        if (pressed & BTN_ENTER) { lcd->in_setup = true; lcd->edit_stage = 0; lcd->clock_set_error = false; }
        if (pressed & BTN_ESC)  lcd->status_page = 0;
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
            lcd->clock_set_error = false;
        }
    } else {
        if (dir != 0) {
            if (it->type != ITEM_MAN && it->type != ITEM_CLOCK_FIELD &&
                it->type != ITEM_PARTY && it->type != ITEM_PARTY_H) lcd->config_dirty = true;
            if (it->type == ITEM_PARTY) {
                party_set(!party_active());
            } else if (it->type == ITEM_PARTY_H) {
                int h = (int)g_party_hours + dir;
                if (h < 1) h = 1;
                if (h > PARTY_MAX_H) h = PARTY_MAX_H;
                g_party_hours = (uint16_t)h;
                if (party_active()) party_set(true); /* laufende Party mit neuer Dauer neu starten */
            } else if (it->type == ITEM_CLOCK_FIELD) {
                lcd->clock_set_error = !clock_adjust_system_time((ClockField)(int)it->min_v, dir);
            } else if (it->type == ITEM_FLOAT || it->type == ITEM_SENSOR) {
                float *v = (float*)it->ptr; *v += dir * it->step;
                if (*v < it->min_v) *v = it->min_v;
                if (*v > it->max_v) *v = it->max_v;
                /* Solar: dT-Aus mindestens 1 K unter dT-Ein halten */
                if (cfg->sol_dt_off > cfg->sol_dt_on - 1.0f) cfg->sol_dt_off = cfg->sol_dt_on - 1.0f;
            } else if (it->type == ITEM_BOOL) *(bool*)it->ptr = !(*(bool*)it->ptr);
            else if (it->type == ITEM_MAN) *(uint8_t*)it->ptr = (*(uint8_t*)it->ptr + dir + 3) % 3;
            else if (it->type == ITEM_U16) {
                int v = (int)(*(uint16_t*)it->ptr) + dir * (int)it->step;
                if (v < (int)it->min_v) v = (int)it->min_v;
                if (v > (int)it->max_v) v = (int)it->max_v;
                *(uint16_t*)it->ptr = (uint16_t)v;
            } else if (it->type == ITEM_TIME) {
                ScheduleTime *t = (ScheduleTime*)it->ptr;
                int minutes = (t->hour < 24 && t->minute < 60)
                    ? t->hour * 60 + t->minute + dir * 15
                    : dir > 0 ? 15 : 23 * 60 + 45;
                if (minutes < 0) minutes = 23 * 60 + 45;
                if (minutes >= 24 * 60) minutes = 0;
                t->hour = (uint8_t)(minutes / 60);
                t->minute = (uint8_t)(minutes % 60);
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
            if (it->type == ITEM_TIME && lcd->edit_stage == 1) lcd->edit_stage = 0;
            else if ((it->type == ITEM_SLOT_FWE || it->type == ITEM_SLOT_HG) && lcd->edit_stage == 1 && ((TimeSlot*)it->ptr)->hour < 24) lcd->edit_stage = 2;
            else lcd->edit_stage = 0;
        }
        if (pressed & BTN_ESC) lcd->edit_stage = 0;
    }
    return true;
}
