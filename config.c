#include "config.h"
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

/* Binär-Header zur Validierung von Dateiformat, Strukturgröße und Prüfsumme */
typedef struct { uint32_t magic, size, crc32; } ConfigHeader;

/* Berechnet eine Standard-CRC32-Prüfsumme (IEEE 802.3), um beschädigte Flash-Dateien zu erkennen */
static uint32_t cfg_crc32(const void *data, size_t len) {
    const uint8_t *b = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= b[i];
        for (int j = 0; j < 8; j++) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
    }
    return ~crc;
}

/* Setzt alle Anlagenparameter und Wochenprogramme auf die dokumentierten Werkseinstellungen zurück */
void config_set_defaults(SystemConfig *cfg) {
    memset(cfg, 0, sizeof(SystemConfig));

    cfg->sensor_corr[3]     = DEF_TF01_CORR_K;

    cfg->fwe_t_soll_default = DEF_FWE_SOLL_C;
    cfg->fwe_max_temp       = DEF_FWE_MAX_C;
    cfg->zirk_stop_hyst_k   = DEF_ZIRK_DIFF_OFF_K;
    cfg->zirk_run_time_s    = DEF_ZIRK_RUN_S;
    cfg->zirk_cooldown_s    = DEF_ZIRK_COOLDOWN_S;

    cfg->hg1_enabled        = true;
    cfg->hg1_slope          = DEF_HG1_SLOPE;
    cfg->hg1_parallel       = DEF_HG1_PARALLEL_K;
    cfg->hg1_min_vl         = DEF_HG1_MIN_VL_C;
    cfg->hg1_max_vl         = DEF_HG1_MAX_VL_C;
    cfg->hg1_summer_off     = DEF_HG1_SUMMER_OFF_C;
    cfg->hg1_pmin           = DEF_HG1_PMIN;
    cfg->hg1_pmax           = DEF_HG1_PMAX;
    cfg->hg1_mixer_gain     = DEF_HG1_MIXER_GAIN;

    cfg->hg2_enabled        = true;
    cfg->hg2_slope          = DEF_HG2_SLOPE;
    cfg->hg2_parallel       = DEF_HG2_PARALLEL_K;
    cfg->hg2_min_vl         = DEF_HG2_MIN_VL_C;
    cfg->hg2_max_vl         = DEF_HG2_MAX_VL_C;
    cfg->hg2_summer_off     = DEF_HG2_SUMMER_OFF_C;
    cfg->hg2_pmin           = DEF_HG2_PMIN;
    cfg->hg2_pmax           = DEF_HG2_PMAX;
    cfg->hg2_mixer_gain     = DEF_HG2_MIXER_GAIN;

    cfg->sol_dt_on          = DEF_SOL_DT_ON_K;
    cfg->sol_dt_off         = DEF_SOL_DT_OFF_K;
    cfg->sol_pmin           = DEF_SOL_PMIN;
    cfg->sol_pmax           = DEF_SOL_PMAX;
    cfg->sol_max_sp_ko      = DEF_SOL_MAX_SP_KO_C;
    cfg->sol_excess_on      = DEF_SOL_EXCESS_ON_C;
    cfg->sol_excess_off     = DEF_SOL_EXCESS_OFF_C;

    cfg->wq1_btemp_min      = DEF_WQ1_BTEMP_MIN_C;
    cfg->wq1_hyst           = DEF_WQ1_HYST_K;
    cfg->wq1_pmin           = DEF_WQ1_PMIN;
    cfg->wq1_pmax           = DEF_WQ1_PMAX;
    cfg->wq1_excess_on      = DEF_WQ1_EXCESS_ON_C;
    cfg->wq1_excess_off     = DEF_WQ1_EXCESS_OFF_C;
    cfg->wq1_lock_min       = DEF_WQ1_LOCK_MIN;
    cfg->wq1_min_ku         = DEF_WQ1_MIN_KU_C;
    cfg->wq1_min_ko         = DEF_WQ1_MIN_KO_C;
    cfg->wq2_min_ku         = DEF_WQ2_MIN_KU_C;
    cfg->wq2_min_ko         = DEF_WQ2_MIN_KO_C;
    for (int d = 0; d < 2; d++) {
        cfg->sched_wq1[d].on  = (ScheduleTime){5, 0};
        cfg->sched_wq1[d].off = (ScheduleTime){21, 0};
    }
    cfg->wq2_enabled        = false;
    cfg->wq2_has_rla        = false;

    /* Standard-Schaltzeiten (Mo-Fr und Sa-So identisch); Stunde = 24 markiert ungenutzte Slots */
    TimeSlot def_fwe[5] = {{6,0,46.0f}, {8,30,42.0f}, {12,0,45.0f}, {18,0,47.0f}, {22,30,40.0f}};
    TimeSlot def_hg1[5] = {{5,0, 0.0f}, {21,0,HG_SLOT_OFF}, {24,0,0.0f}, {24,0,0.0f}, {24,0,0.0f}};
    TimeSlot def_hg2[5] = {{5,0, 0.0f}, {22,0,HG_SLOT_OFF}, {24,0,0.0f}, {24,0,0.0f}, {24,0,0.0f}};

    for (int d = 0; d < 2; d++) {
        memcpy(cfg->sched_fwe[d], def_fwe, sizeof(def_fwe));
        memcpy(cfg->sched_hg1[d], def_hg1, sizeof(def_hg1));
        memcpy(cfg->sched_hg2[d], def_hg2, sizeof(def_hg2));
    }
}

uint16_t g_fw_pump_min_pct = DEF_FW_PUMP_MIN_PCT;

static void fw_pump_min_load(void) {
    FILE *fp = fopen(FW_PUMP_MIN_FILE, "r");
    if (!fp) return;
    unsigned v = 0;
    if (fscanf(fp, "%u", &v) == 1 && v >= FW_PUMP_MIN_LOW_PCT && v <= FW_PUMP_MIN_HIGH_PCT)
        g_fw_pump_min_pct = (uint16_t)v;
    fclose(fp);
}

static void fw_pump_min_save(void) {
    FILE *fp = fopen(FW_PUMP_MIN_FILE, "w");
    if (!fp) return;
    fprintf(fp, "%u\n", (unsigned)g_fw_pump_min_pct);
    fflush(fp); fsync(fileno(fp));
    fclose(fp);
}

/* Speichert die Konfiguration atomar (erst in .tmp schreiben, fsync auf Flash, dann umbenennen) */
bool config_save(const SystemConfig *cfg) {
    mkdir("/var/lib/varmeco_ctrl", 0755);
    fw_pump_min_save();
    FILE *fp = fopen(CONFIG_TMP_FILE, "wb");
    if (!fp) return false;

    /* Handbetrieb-Overrides vor dem Speichern löschen, damit die Anlage nach Reboot sicher im Automatikbetrieb startet */
    SystemConfig clean = *cfg;
    memset(clean.manual_mode, MAN_AUTO, sizeof(clean.manual_mode));

    ConfigHeader hdr = { CONFIG_MAGIC, sizeof(SystemConfig), cfg_crc32(&clean, sizeof(SystemConfig)) };
    bool ok = (fwrite(&hdr, sizeof(hdr), 1, fp) == 1) && (fwrite(&clean, sizeof(SystemConfig), 1, fp) == 1);
    if (ok) { fflush(fp); fsync(fileno(fp)); }
    fclose(fp);

    if (!ok) { unlink(CONFIG_TMP_FILE); return false; }
    return (rename(CONFIG_TMP_FILE, CONFIG_FILE) == 0);
}

/* Lädt die gespeicherte Konfiguration; bei fehlender/defekter Datei oder Versionssprung greifen Werkseinstellungen */
bool config_load(SystemConfig *cfg) {
    fw_pump_min_load();
    FILE *fp = fopen(CONFIG_FILE, "rb");
    if (!fp) { config_set_defaults(cfg); return false; }
    /* Dateien ohne die am Ende angehängten Felder sind kürzer; diese behalten die Werkseinstellung */
    const size_t old_size = offsetof(SystemConfig, wq1_min_ko);
    ConfigHeader hdr;
    SystemConfig tmp;
    config_set_defaults(&tmp);
    if (fread(&hdr, sizeof(hdr), 1, fp) != 1 || hdr.magic != CONFIG_MAGIC ||
        hdr.size < old_size || hdr.size > sizeof(SystemConfig) || hdr.size % sizeof(float) != 0 ||
        fread(&tmp, hdr.size, 1, fp) != 1 || cfg_crc32(&tmp, hdr.size) != hdr.crc32) {
        fclose(fp); config_set_defaults(cfg); return false;
    }
    fclose(fp);
    memcpy(cfg, &tmp, sizeof(SystemConfig));
    memset(cfg->manual_mode, MAN_AUTO, sizeof(cfg->manual_mode));
    return true;
}

/* Wertet das Wochenprogramm (Index 0 = Mo-Fr, Index 1 = Sa-So) für die aktuelle Uhrzeit aus */
static float eval_schedule(const TimeSlot slots[2][SCHEDULE_SLOTS], float fallback) {
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    int today = (tm_now.tm_wday == 0 || tm_now.tm_wday == 6) ? 1 : 0;            /* Heutiges Tagesprofil */
    int yest  = (tm_now.tm_wday == 1) ? 1 : ((tm_now.tm_wday == 6) ? 0 : today); /* Profil des Vortags (für Nachtübergang) */
    int now_min = tm_now.tm_hour * 60 + tm_now.tm_min;
    float val = fallback;
    int best = -1;

    /* 1. Den spätesten bereits erreichten Schaltpunkt des heutigen Tages suchen */
    for (int i = 0; i < SCHEDULE_SLOTS; i++) {
        if (slots[today][i].hour >= 24) continue;
        int sm = slots[today][i].hour * 60 + slots[today][i].minute;
        if (sm <= now_min && sm >= best) { best = sm; val = slots[today][i].value; }
    }
    if (best >= 0) return val;

    /* 2. Falls vor dem ersten Schaltpunkt heute (z. B. 02:00 Uhr): letzten Schaltpunkt vom Vortag übernehmen */
    for (int i = 0; i < SCHEDULE_SLOTS; i++) {
        if (slots[yest][i].hour >= 24) continue;
        int sm = slots[yest][i].hour * 60 + slots[yest][i].minute;
        if (sm >= best) { best = sm; val = slots[yest][i].value; }
    }
    return val;
}

/* Party-Modus: Ende als monotone Zeit, damit ein Verstellen der Uhr die Dauer nicht ändert */
uint16_t g_party_hours = PARTY_DEFAULT_H;
static time_t s_party_end = 0;

static time_t monotonic_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

void party_set(bool on) { s_party_end = on ? monotonic_s() + (time_t)g_party_hours * 3600 : 0; }

uint32_t party_remaining_s(void) {
    time_t now = monotonic_s();
    return (s_party_end > now) ? (uint32_t)(s_party_end - now) : 0;
}

bool party_active(void) { return party_remaining_s() > 0; }

/* Höchster Wert aller aktiven Schaltpunkte (Werktag und Wochenende), "HK AUS" zählt nicht */
static float schedule_max(const TimeSlot slots[2][SCHEDULE_SLOTS], float fallback) {
    float best = 0.0f;
    bool found = false;
    for (int d = 0; d < 2; d++) {
        for (int i = 0; i < SCHEDULE_SLOTS; i++) {
            const TimeSlot *ts = &slots[d][i];
            if (ts->hour >= 24 || ts->value <= HG_SLOT_OFF + 1.0f) continue;
            if (!found || ts->value > best) { best = ts->value; found = true; }
        }
    }
    return found ? best : fallback;
}

/* Gibt die aktuell gültige Warmwasser-Solltemperatur (°C) laut Zeitprogramm zurück */
float config_get_active_fwe_soll(const SystemConfig *cfg) {
    if (party_active()) return schedule_max(cfg->sched_fwe, cfg->fwe_t_soll_default);
    return eval_schedule(cfg->sched_fwe, cfg->fwe_t_soll_default);
}
/* Gibt die aktuell gültige Heizkurven-Parallelverschiebung (K) oder HG_SLOT_OFF für HG1/HG2 zurück */
float config_get_active_hg_shift(const SystemConfig *cfg, int hg_id) {
    if (party_active()) return schedule_max(hg_id == 1 ? cfg->sched_hg1 : cfg->sched_hg2, 0.0f);
    return eval_schedule(hg_id == 1 ? cfg->sched_hg1 : cfg->sched_hg2, 0.0f);
}

static int schedule_minutes(ScheduleTime t) {
    if (t.hour >= 24 || t.minute >= 60) return -1;
    return t.hour * 60 + t.minute;
}

static int wq1_profile_for_weekday(int weekday) {
    return weekday >= 5 ? 1 : 0;
}

bool config_wq1_window_active(const SystemConfig *cfg, int weekday, int minute_of_day) {
    if (weekday < 0 || weekday > 6 || minute_of_day < 0 || minute_of_day >= 24 * 60) return false;

    const TimeWindow *today = &cfg->sched_wq1[wq1_profile_for_weekday(weekday)];
    int on = schedule_minutes(today->on);
    int off = schedule_minutes(today->off);
    if (on >= 0 && off >= 0) {
        if (on < off && minute_of_day >= on && minute_of_day < off) return true;
        if (on > off && minute_of_day >= on) return true;
    }

    int yesterday = (weekday + 6) % 7;
    const TimeWindow *previous = &cfg->sched_wq1[wq1_profile_for_weekday(yesterday)];
    int previous_on = schedule_minutes(previous->on);
    int previous_off = schedule_minutes(previous->off);
    return previous_on > previous_off && minute_of_day < previous_off;
}
