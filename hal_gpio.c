#define _GNU_SOURCE
#include "hal_odroid.h"
#include "fws_control.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <gpiod.h>

extern volatile int g_running;

static struct gpiod_line_request *s_req_exp1 = NULL; // TCA6424 @ 0x23
static struct gpiod_line_request *s_req_exp3 = NULL; // PCF8574 @ 0x20
static unsigned int s_off_ssr[SSR_COUNT];
static unsigned int s_off_zr = 0, s_off_vent = 0;
static unsigned int s_off_sol_fg = 0, s_off_wq1_af = 0, s_off_wq2_af = 0;
static unsigned int s_off_hg1_up = 0, s_off_hg1_dn = 0, s_off_hg2_up = 0, s_off_hg2_dn = 0;

static volatile float s_ssr_duty[SSR_COUNT] = {0};
static pthread_mutex_t s_i2c_mutex = PTHREAD_MUTEX_INITIALIZER;
static int s_input_fd = -1;

static void set_exp1(unsigned int off, bool on) {
    if (!s_req_exp1) return;
    pthread_mutex_lock(&s_i2c_mutex);
    gpiod_line_request_set_value(s_req_exp1, off, on ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
    pthread_mutex_unlock(&s_i2c_mutex);
}

static void set_exp3(unsigned int off, bool on) {
    if (!s_req_exp3) return;
    pthread_mutex_lock(&s_i2c_mutex);
    gpiod_line_request_set_value(s_req_exp3, off, on ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
    pthread_mutex_unlock(&s_i2c_mutex);
}

void hal_set_ssr_duty(SsrChannel ch, float duty) {
    if (ch < SSR_COUNT) s_ssr_duty[ch] = duty;
}

// Callbacks für alle Module
void hw_set_pump_zr(bool on) { set_exp1(s_off_zr, on); }
void hw_set_sol_kol_pwm(float d) { hal_set_ssr_duty(SSR_SOL_KOL_P, d); }
void hw_set_sol_hk_pwm(float d)  { hal_set_ssr_duty(SSR_SOL_HK_P, d); }
void hw_set_sol_fg_valve(bool on){ set_exp3(s_off_sol_fg, on); }
void hw_set_hg_pump_pwm(int id, float d) { hal_set_ssr_duty(id == 1 ? SSR_HG1_P : SSR_HG2_P, d); }

void hw_set_hg_mixer(int id, int dir) {
    unsigned int up = (id == 1) ? s_off_hg1_up : s_off_hg2_up;
    unsigned int dn = (id == 1) ? s_off_hg1_dn : s_off_hg2_dn;
    set_exp3(up, false); set_exp3(dn, false); // Immer zuerst beide AUS
    if (dir > 0) set_exp3(up, true);
    else if (dir < 0) set_exp3(dn, true);
}

void hw_set_wq1_outputs(float rla, float p, bool fg, bool af) {
    (void)rla; hal_set_ssr_duty(SSR_WQ1_P, p); hal_set_ssr_duty(SSR_WQ1_FG_V, fg ? 1.0f : 0.0f); set_exp3(s_off_wq1_af, af);
}
void hw_set_wq2_outputs(float rla, float p, bool fg, bool af) {
    hal_set_ssr_duty(SSR_WQ2_RLA_P, rla); hal_set_ssr_duty(SSR_WQ2_P, p); hal_set_ssr_duty(SSR_WQ2_FG_V, fg ? 1.0f : 0.0f); set_exp3(s_off_wq2_af, af);
}

static struct gpiod_line_request* req_chip_lines(struct gpiod_chip *chip, unsigned int *offs, int cnt) {
    struct gpiod_line_settings *st = gpiod_line_settings_new();
    gpiod_line_settings_set_direction(st, GPIOD_LINE_DIRECTION_OUTPUT);
    gpiod_line_settings_set_active_low(st, true); // Hardware ist Active-Low!
    gpiod_line_settings_set_output_value(st, GPIOD_LINE_VALUE_INACTIVE);

    struct gpiod_line_config *lc = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lc, offs, cnt, st);
    struct gpiod_request_config *rc = gpiod_request_config_new();
    gpiod_request_config_set_consumer(rc, CONSUMER_NAME);

    struct gpiod_line_request *req = gpiod_chip_request_lines(chip, rc, lc);
    gpiod_request_config_free(rc); gpiod_line_config_free(lc); gpiod_line_settings_free(st);
    return req;
}

bool hal_init_gpio(void) {
    DIR *dir = opendir("/dev");
    if (!dir) return false;
    struct dirent *e;
    char path[512];

    while ((e = readdir(dir)) != NULL) {
        if (strncmp(e->d_name, "gpiochip", 8) != 0) continue;
        snprintf(path, sizeof(path), "/dev/%s", e->d_name);
        struct gpiod_chip *chip = gpiod_chip_open(path);
        if (!chip) continue;

        int fw = gpiod_chip_get_line_offset_from_name(chip, LINE_PUMP_FW);
        if (fw >= 0) {
            s_off_ssr[SSR_PUMP_FW]   = fw;
            s_off_ssr[SSR_SOL_KOL_P] = gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_KOL_P);
            s_off_ssr[SSR_SOL_HK_P]  = gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_HK_P);
            s_off_ssr[SSR_HG1_P]     = gpiod_chip_get_line_offset_from_name(chip, LINE_HG1_P);
            s_off_ssr[SSR_HG2_P]     = gpiod_chip_get_line_offset_from_name(chip, LINE_HG2_P);
            s_off_ssr[SSR_WQ1_P]     = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ1_P);
            s_off_ssr[SSR_WQ1_FG_V]  = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ1_FG_V);
            s_off_ssr[SSR_WQ2_P]     = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_P);
            s_off_ssr[SSR_WQ2_FG_V]  = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_FG_V);
            s_off_ssr[SSR_WQ2_RLA_P] = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_RLA_P);
            s_off_zr   = gpiod_chip_get_line_offset_from_name(chip, LINE_PUMP_ZR);
            s_off_vent = gpiod_chip_get_line_offset_from_name(chip, LINE_VENT_FW);

            unsigned int offs[12] = {
                s_off_ssr[0], s_off_ssr[1], s_off_ssr[2], s_off_ssr[3], s_off_ssr[4],
                s_off_ssr[5], s_off_ssr[6], s_off_ssr[7], s_off_ssr[8], s_off_ssr[9],
                s_off_zr, s_off_vent
            };
            s_req_exp1 = req_chip_lines(chip, offs, 12);
        } else if (gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_FG_V) >= 0) {
            s_off_sol_fg = gpiod_chip_get_line_offset_from_name(chip, LINE_SOL_FG_V);
            s_off_wq1_af = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ1_AF);
            s_off_wq2_af = gpiod_chip_get_line_offset_from_name(chip, LINE_WQ2_AF);
            s_off_hg1_dn = gpiod_chip_get_line_offset_from_name(chip, LINE_HG1_MI_DN);
            s_off_hg1_up = gpiod_chip_get_line_offset_from_name(chip, LINE_HG1_MI_UP);
            s_off_hg2_dn = gpiod_chip_get_line_offset_from_name(chip, LINE_HG2_MI_DN);
            s_off_hg2_up = gpiod_chip_get_line_offset_from_name(chip, LINE_HG2_MI_UP);

            unsigned int offs[7] = {
                s_off_sol_fg, s_off_wq1_af, s_off_wq2_af,
                s_off_hg1_dn, s_off_hg1_up, s_off_hg2_dn, s_off_hg2_up
            };
            s_req_exp3 = req_chip_lines(chip, offs, 7);
        }
        gpiod_chip_close(chip);
    }
    closedir(dir);

    // Input-Keys öffnen
    dir = opendir("/dev/input");
    if (dir) {
        char name[128];
        while ((e = readdir(dir)) != NULL) {
            if (strncmp(e->d_name, "event", 5) != 0) continue;
            snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
            int fd = open(path, O_RDONLY | O_NONBLOCK);
            if (fd >= 0 && ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 && strstr(name, "gpio-keys")) {
                s_input_fd = fd; break;
            }
            if (fd >= 0) close(fd);
        }
        closedir(dir);
    }
    return (s_req_exp1 != NULL && s_req_exp3 != NULL);
}

uint8_t hw_read_keys(void) {
    if (s_input_fd < 0) return 0;
    struct input_event ev;
    uint8_t m = 0;
    while (read(s_input_fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type == EV_KEY && (ev.value == 1 || ev.value == 2)) {
            if (ev.code == KEY_ESC) m |= BTN_ESC;
            else if (ev.code == KEY_ENTER) m |= BTN_ENTER;
            else if (ev.code == KEY_UP) m |= BTN_UP;
            else if (ev.code == KEY_DOWN) m |= BTN_DOWN;
        }
    }
    return m;
}

void* ssr_pwm_thread(void* arg) {
    (void)arg;
    // 50 Vollwellen à 20 ms = 1 Sekunde Raster für alle 10 SSR-Kanäle gleichzeitig!
    while (g_running) {
        for (int wave = 0; wave < 50 && g_running; wave++) {
            float thresh = (float)wave / 50.0f;
            for (int ch = 0; ch < SSR_COUNT; ch++) {
                float d = s_ssr_duty[ch];
                if (d > 0.01f && d < 0.15f) d = 0.15f;
                set_exp1(s_off_ssr[ch], (d > 0.01f && thresh < d));
            }
            usleep(20000); // 20 ms Vollwelle
        }
    }
    for (int ch = 0; ch < SSR_COUNT; ch++) set_exp1(s_off_ssr[ch], false);
    return NULL;
}

void hal_cleanup_gpio(void) {
    if (s_req_exp1) { gpiod_line_request_release(s_req_exp1); s_req_exp1 = NULL; }
    if (s_req_exp3) { gpiod_line_request_release(s_req_exp3); s_req_exp3 = NULL; }
    if (s_input_fd >= 0) { close(s_input_fd); s_input_fd = -1; }
}
