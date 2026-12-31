#include "fws_control.h"
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include "clock_control.h"

#define LCD_DEVICE_PATH  "/dev/lcd"
#define LCD_BL_TIMEOUT_S 60

void lcd_format_setup_line(const LcdDisplay *lcd, const SystemConfig *cfg, char *l1, char *l2);

/* Schaltet die Display-Hintergrundbeleuchtung per Kernel-LCD-Escape-Sequenz und setzt den 60s-Timer zurück */
void lcd_set_backlight(LcdDisplay *lcd, bool on) {
    if (lcd->fd < 0) return;
    if (on) {
        lcd->bl_timer_s = LCD_BL_TIMEOUT_S;
        if (!lcd->backlight_on) {
            if (write(lcd->fd, "\x1b[L+", 4) < 0) {}
            lcd->backlight_on = true;
            lcd->last_screen[0] = '\0'; // Erzwingt sofortiges Neuzeichnen beim Aufwecken
        }
    } else if (lcd->backlight_on) {
        if (write(lcd->fd, "\x1b[L-", 4) < 0) {}
        lcd->backlight_on = false;
    }
}

/* Öffnet /dev/lcd, löscht den Bildschirm, blendet den Cursor aus und aktiviert die Beleuchtung */
void lcd_init(LcdDisplay *lcd) {
    memset(lcd, 0, sizeof(LcdDisplay));
    lcd->fd = open(LCD_DEVICE_PATH, O_WRONLY | O_NONBLOCK);
    if (lcd->fd < 0) return;
    if (write(lcd->fd, "\x1b[2J\x1b[H\x1b[?25l", 13) < 0) {}
    usleep(5000);
    lcd_set_backlight(lcd, true);
}

/* Schaltet beim Programmende die Beleuchtung aus und zeigt eine Abschiedsmeldung an */
void lcd_cleanup(LcdDisplay *lcd) {
    if (lcd->fd >= 0) {
        lcd_set_backlight(lcd, false);
        if (write(lcd->fd, "\x1b[2J\x1b[HSystem gestoppt     ", 27) < 0) {}
        close(lcd->fd);
        lcd->fd = -1;
    }
}

/* Sekündlicher Timeout-Zähler: speichert ungesicherte Setup-Änderungen und schaltet nach 60s das Licht aus */
void lcd_tick_1s(LcdDisplay *lcd, SystemConfig *cfg) {
    if (lcd->fd < 0 || !lcd->backlight_on) return;
    if (lcd->bl_timer_s > 0) lcd->bl_timer_s--;
    if (lcd->bl_timer_s == 0) {
        if (lcd->in_setup && lcd->config_dirty) { config_save(cfg); lcd->config_dirty = false; }
        lcd_set_backlight(lcd, false);
        lcd->in_setup = false; lcd->edit_stage = 0; lcd->status_page = 0;
    }
}

/* Aktualisiert den 2x20-Zeichen-Bildschirminhalt nur bei aktivem Backlight und tatsächlicher Textänderung */
void lcd_update_system(LcdDisplay *lcd, const SystemConfig *cfg, float t_soll, float t_ein, float t_aus, float t_zrk,
                       float flow, float fws_pwm, bool zirk_on, uint32_t nn_steps,
                       const SolarController *sol, float t_koll, float t_sp_ko, float t_sp_r2,
                       const HeatingCircuit *hg1, const HeatingCircuit *hg2, float t_aus_luft,
                       const HeatSourceController *wq, float t_wq1_vl) {
    // Keine I2C-Last erzeugen, wenn Display-Beleuchtung aus ist!
    if (lcd->fd < 0 || !lcd->backlight_on) return;

    char l1[32], l2[32];
    if (lcd->in_setup) {
        lcd_format_setup_line(lcd, cfg, l1, l2);
        if (lcd->clock_set_error) snprintf(l2, sizeof(l2), " Zeit setzen FEHLER");
    } else {
        /* 6 Statusseiten: Warmwasser, Zirkulation, Solar, Heizkreise, Wärmequellen und Uhr */
        switch (lcd->status_page) {
            case 0: snprintf(l1, sizeof(l1), "WW:%4.1f/%4.1fC %4.1fL", t_aus, t_soll, flow);
                    snprintf(l2, sizeof(l2), "FWE:%2.0fC PWM:%3.0f%% Z:%d", t_ein, fws_pwm * 100.0f, zirk_on);
                    if (party_active()) {
                        uint32_t rest = party_remaining_s();
                        snprintf(l2, sizeof(l2), "** PARTY %2u:%02uh **", (unsigned)(rest / 3600), (unsigned)(rest / 60 % 60));
                    }
                    break;
            case 1: snprintf(l1, sizeof(l1), "WW-Soll:  %4.1f C    ", t_soll);
                    snprintf(l2, sizeof(l2), "Zirk:%-6s ZR:%4.1fC", zirk_on ? "AKTIV" : "BEREIT", t_zrk); break;
            case 2: snprintf(l1, sizeof(l1), "Koll:%3.0fC  SP-O:%2.0fC ", t_koll, t_sp_ko);
                    snprintf(l2, sizeof(l2), "Sol:%s  SP-R2:%2.0fC", sol->fg_valve_on ? "LADEN" : "AUS  ", t_sp_r2); break;
            case 3: snprintf(l1, sizeof(l1), "HG1:%2.0f/%2.0f HG2:%2.0f/%2.0f", hg1->active ? hg1->target_vl : 0.0f, hg1->pump_pwm * 100.0f, hg2->active ? hg2->target_vl : 0.0f, hg2->pump_pwm * 100.0f);
                    snprintf(l2, sizeof(l2), "Aussen:%5.1f C      ", t_aus_luft); break;
            case 4: snprintf(l1, sizeof(l1), "HV:%3.0fC %-4s NN:%4u", t_wq1_vl, wq->wq1_active ? "EIN" : "AUS", nn_steps);
                    snprintf(l2, sizeof(l2), "WP:%-4s Sperre:%3um ", wq->wq2_request ? "EIN" : "AUS", wq->wq1_lock_timer_s / 60); break;
            case 5: {
                struct tm now;
                if (clock_get_local_time(&now)) {
                    snprintf(l1, sizeof(l1), "Datum: ");
                    strftime(l1 + 7, sizeof(l1) - 7, "%d.%m.%Y", &now);
                    snprintf(l2, sizeof(l2), "Uhrzeit: ");
                    strftime(l2 + 9, sizeof(l2) - 9, "%H:%M:%S", &now);
                } else {
                    snprintf(l1, sizeof(l1), "Systemzeit nicht verf.");
                    snprintf(l2, sizeof(l2), "                    ");
                }
                break;
            }
        }
    }

    /* Nur bei geändertem Display-Inhalt auf /dev/lcd schreiben (minimiert I2C-Bus-Traffic) */
    char scr[41];
    snprintf(scr, sizeof(scr), "%-20.20s%-20.20s", l1, l2);
    if (strcmp(scr, lcd->last_screen) != 0) {
        char out[64];
        int len = snprintf(out, sizeof(out), "\x1b[H%.20s\n%.20s", scr, scr + 20);
        if (write(lcd->fd, out, len) < 0) {}
        strcpy(lcd->last_screen, scr);
    }
}
