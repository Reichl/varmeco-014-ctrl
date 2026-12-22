#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

typedef struct {
    uint32_t magic;
    uint32_t size;
    uint32_t crc32;
} ConfigHeader;

static uint32_t cfg_crc32(const void *data, size_t len) {
    const uint8_t *b = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= b[i];
        for (int j = 0; j < 8; j++) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
    }
    return ~crc;
}

void config_set_defaults(SystemConfig *cfg) {
    memset(cfg, 0, sizeof(SystemConfig));

    // 1. FWS & Zirkulation
    cfg->fwe_t_soll_default = 45.0f;
    cfg->fwe_max_temp       = 65.0f;
    cfg->zirk_stop_hyst_k   = 3.0f;
    cfg->zirk_run_time_s    = 180;
    cfg->zirk_cooldown_s    = 900;

    // 2. Heizkreis 1 (z.B. Fußbodenheizung)
    cfg->hg1_enabled    = true;
    cfg->hg1_slope      = 0.6f;
    cfg->hg1_parallel   = 6.0f;
    cfg->hg1_min_vl     = 20.0f;
    cfg->hg1_max_vl     = 45.0f;
    cfg->hg1_summer_off = 20.0f;

    // 3. Heizkreis 2 (z.B. Heizkörper)
    cfg->hg2_enabled    = true;
    cfg->hg2_slope      = 1.5f;
    cfg->hg2_parallel   = 20.0f;
    cfg->hg2_min_vl     = 35.0f;
    cfg->hg2_max_vl     = 65.0f;
    cfg->hg2_summer_off = 20.0f;

    // 4. Solar
    cfg->sol_dt_on     = 8.0f;
    cfg->sol_dt_off    = 4.0f;
    cfg->sol_max_sp_ko = 85.0f;
    cfg->sol_koll_max  = 115.0f;

    // 5. Wärmequellen (WQ1 Holzvergaser, WQ2 Wärmepumpe)
    cfg->wq1_start_vl  = 62.0f;
    cfg->wq1_target_vl = 78.0f;
    cfg->wq1_overheat  = 88.0f;
    cfg->wq2_enabled   = false;
    cfg->wq2_has_rla   = false;

    // 6. Standard-Schaltzeiten (Mo-Fr [0] und Sa-So)
    TimeSlot def_fwe[5] = {{6,0,46.0f}, {8,30,42.0f}, {12,0,45.0f}, {18,0,47.0f}, {22,30,40.0f}};
    TimeSlot def_hg[5]  = {{6,0, 0.0f}, {8,30,-2.0f}, {15,30, 0.0f}, {22,0,HG_SLOT_OFF}, {24,0,0.0f}};

    for (int d = 0; d < 2; d++) {
        memcpy(cfg->sched_fwe[d], def_fwe, sizeof(def_fwe));
        memcpy(cfg->sched_hg1[d], def_hg,  sizeof(def_hg));
        memcpy(cfg->sched_hg2[d], def_hg,  sizeof(def_hg));
    }
}

bool config_save(const SystemConfig *cfg) {
    mkdir("/var/lib/varmeco_ctrl", 0755);
    FILE *fp = fopen(CONFIG_TMP_FILE, "wb");
    if (!fp) return false;

    ConfigHeader hdr = { CONFIG_MAGIC, sizeof(SystemConfig), cfg_crc32(cfg, sizeof(SystemConfig)) };
    bool ok = (fwrite(&hdr, sizeof(hdr), 1, fp) == 1) && (fwrite(cfg, sizeof(SystemConfig), 1, fp) == 1);
    if (ok) { fflush(fp); fsync(fileno(fp)); }
    fclose(fp);

    if (!ok) { unlink(CONFIG_TMP_FILE); return false; }
    if (rename(CONFIG_TMP_FILE, CONFIG_FILE) != 0) return false;
    printf("[CFG] Konfiguration sicher auf Flash gespeichert.\n");
    return true;
}

bool config_load(SystemConfig *cfg) {
    FILE *fp = fopen(CONFIG_FILE, "rb");
    if (!fp) { config_set_defaults(cfg); return false; }

    ConfigHeader hdr;
    SystemConfig tmp;
    if (fread(&hdr, sizeof(hdr), 1, fp) != 1 || hdr.magic != CONFIG_MAGIC || hdr.size != sizeof(SystemConfig) ||
        fread(&tmp, sizeof(tmp), 1, fp) != 1 || cfg_crc32(&tmp, sizeof(tmp)) != hdr.crc32) {
        fclose(fp);
        config_set_defaults(cfg);
        return false;
    }
    fclose(fp);
    memcpy(cfg, &tmp, sizeof(SystemConfig));
    printf("[CFG] Gespeicherte Konfiguration geladen.\n");
    return true;
}

static float eval_schedule(const TimeSlot slots[2][SCHEDULE_SLOTS], float fallback) {
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    int today = (tm_now.tm_wday == 0 || tm_now.tm_wday == 6) ? 1 : 0;
    int yest  = (tm_now.tm_wday == 1) ? 1 : ((tm_now.tm_wday == 6) ? 0 : today);

    int now_min = tm_now.tm_hour * 60 + tm_now.tm_min;
    float active_val = fallback;
    int best_min = -1;

    for (int i = 0; i < SCHEDULE_SLOTS; i++) {
        if (slots[today][i].hour >= 24) continue;
        int s_min = slots[today][i].hour * 60 + slots[today][i].minute;
        if (s_min <= now_min && s_min >= best_min) {
            best_min = s_min;
            active_val = slots[today][i].value;
        }
    }
    if (best_min >= 0) return active_val;

    for (int i = 0; i < SCHEDULE_SLOTS; i++) {
        if (slots[yest][i].hour >= 24) continue;
        int s_min = slots[yest][i].hour * 60 + slots[yest][i].minute;
        if (s_min >= best_min) {
            best_min = s_min;
            active_val = slots[yest][i].value;
        }
    }
    return active_val;
}

float config_get_active_fwe_soll(const SystemConfig *cfg) {
    return eval_schedule(cfg->sched_fwe, cfg->fwe_t_soll_default);
}

float config_get_active_hg_shift(const SystemConfig *cfg, int hg_id) {
    return eval_schedule(hg_id == 1 ? cfg->sched_hg1 : cfg->sched_hg2, 0.0f);
}
