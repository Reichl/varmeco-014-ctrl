#include "web_telemetry.h"
#include <stdio.h>
#include <unistd.h>
#include <time.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>

#define CSV_KEEP_FILES 365 /* so viele Tagesdateien bleiben erhalten */

static int is_daily_csv(const struct dirent *e) {
    return strlen(e->d_name) == 22 && strncmp(e->d_name, "varmeco_", 8) == 0 &&
           strcmp(e->d_name + 18, ".csv") == 0;
}

/* Löscht die ältesten Tagesdateien. Gezählt werden Dateien statt Tage, damit eine falsch gestellte Uhr nicht alles löscht */
static void prune_csv_logs(void) {
    struct dirent **list;
    int n = scandir(CSV_LOG_DIR, &list, is_daily_csv, alphasort);
    if (n < 0) return;
    for (int i = 0; i < n; i++) {
        if (i < n - CSV_KEEP_FILES) {
            char path[128];
            snprintf(path, sizeof(path), "%s/%.22s", CSV_LOG_DIR, list[i]->d_name);
            unlink(path);
        }
        free(list[i]);
    }
    free(list);
}

/* Erstellt das Verzeichnis für die täglichen CSV-Protokolldateien, falls noch nicht vorhanden */
void telemetry_init(void) {
    mkdir(CSV_LOG_DIR, 0755);
}

/* Exportiert sekündlich Live-Daten für das Web-Dashboard (/run) und schreibt alle 10s (bzw. bei Zapfung) ins CSV */
void telemetry_update_1s(const SystemConfig *cfg,
                         float t_fwe_soll, float t_fwe_ein, float t_fwe_aus, float t_fwe_zirk,
                         float flow_l_min, float fws_pwm, bool zirk_on, uint32_t nn_steps, float nn_corr,
                         const SolarController *sol, float t_koll, float t_sol_vl,
                         float t_sp_ko, float t_sp_ku, float t_sp_r1, float t_sp_r2,
                         const HeatingCircuit *hg1, float t_hg1_vl, float t_hg1_rl,
                         const HeatingCircuit *hg2, float t_hg2_vl, float t_hg2_rl,
                         float t_aussen,
                         const HeatSourceController *wq, float t_wq1_vl, float t_wq1_rl,
                         const float temperatures[SENS_COUNT],
                         const bool temperature_valid[SENS_COUNT],
                         const float outputs[OUT_COUNT]) {
    static const char *sensor_names[SENS_COUNT] = {
        "FWE Eintritt", "FWE Austritt", "FWE Zirkulation",
        "WQ1 Vorlauf", "WQ1 Ruecklauf", "WQ2 Vorlauf", "WQ2 Ruecklauf",
        "Heizkreis 1 Vorlauf", "Heizkreis 1 Ruecklauf", "Heizkreis 2 Vorlauf", "Heizkreis 2 Ruecklauf",
        "Aussentemperatur", "Solarkollektor", "Solar Vorlauf",
        "Puffer Kopf", "Puffer Kuppel", "Puffer R1", "Puffer R2"
    };
    static const char *output_names[OUT_COUNT] = {
        "Frischwasserpumpe", "Zirkulationspumpe", "Solarkollektorpumpe", "Solar-Heizkreispumpe",
        "Solar-Freigabeventil", "Heizkreis 1 Pumpe", "Heizkreis 1 Mischer auf", "Heizkreis 1 Mischer zu",
        "Heizkreis 2 Pumpe", "Heizkreis 2 Mischer auf", "Heizkreis 2 Mischer zu",
        "WQ1 Pumpe", "WQ1 Freigabeventil", "WQ1 Anforderung (AF)", "WQ2 Anforderung (AF)", "WQ2 Pumpe",
        "WQ2 Freigabeventil", "WQ2 Ruecklaufpumpe", "Frischwasser-Ventil"
    };
    static const bool output_is_pump[OUT_COUNT] = {
        true, false, true, true, false, true, false, false, true,
        false, false, true, false, false, false, true, false, true, false
    };
    time_t now = time(NULL);
    struct tm tm_now = {0};
    bool local_time_valid = localtime_r(&now, &tm_now) != NULL;
    char date_text[16] = "--.--.----";
    char time_text[16] = "--:--:--";
    if (local_time_valid) {
        strftime(date_text, sizeof(date_text), "%d.%m.%Y", &tm_now);
        strftime(time_text, sizeof(time_text), "%H:%M:%S", &tm_now);
    } else {
        tm_now.tm_wday = 1;
    }
    int wq1_profile = (tm_now.tm_wday == 0 || tm_now.tm_wday == 6) ? 1 : 0;
    const TimeWindow *wq1_window = &cfg->sched_wq1[wq1_profile];

    // 1. Jede Sekunde: Live-JSON im RAM (/run) aktualisieren (0 Flash-Verschleiss!)
    FILE *fp = fopen(JSON_STATUS_TMP, "w");
    if (fp) {
        fprintf(fp,
            "{\n"
            "  \"ts\": %ld,\n"
            "  \"clock\": {\"valid\": %s, \"date\": \"%s\", \"time\": \"%s\"},\n"
            "  \"fws\": {\"soll\": %.1f, \"ein\": %.1f, \"aus\": %.1f, \"zirk\": %.1f, \"flow\": %.1f, \"pwm\": %.0f, \"zirk_on\": %d, \"nn_steps\": %u},\n"
            "  \"solar\": {\"koll\": %.1f, \"vl\": %.1f, \"kol_pwm\": %.0f, \"hk_pwm\": %.0f, \"fg_v\": %d},\n"
            "  \"speicher\": {\"ko\": %.1f, \"ku\": %.1f, \"r1\": %.1f, \"r2\": %.1f},\n"
            "  \"hg1\": {\"on\": %d, \"soll\": %.1f, \"vl\": %.1f, \"rl\": %.1f, \"pwm\": %.0f, \"mix\": %d},\n"
            "  \"hg2\": {\"on\": %d, \"soll\": %.1f, \"vl\": %.1f, \"rl\": %.1f, \"pwm\": %.0f, \"mix\": %d},\n"
            "  \"aussen\": %.1f,\n"
            "  \"party\": {\"on\": %d, \"rest_s\": %u},\n"
            "  \"wq\": {\"wq1_on\": %d, \"wq1_af\": %d, \"wq1_vl\": %.1f, \"wq1_rl\": %.1f, \"wq1_pwm\": %.0f, \"wq2_req\": %d, \"lock_s\": %u},\n"
            "  \"wq1_af_settings\": {\"t_min_ku\": %.1f, \"t_min_ko\": %.1f, \"profile\": \"%s\", \"on\": \"%02u:%02u\", \"off\": \"%02u:%02u\"},\n"
            "  \"wq2_settings\": {\"t_min_ku\": %.1f, \"t_min_ko\": %.1f},\n"
            "  \"temperatures\": [",
            (long)now,
            local_time_valid ? "true" : "false", date_text, time_text,
            t_fwe_soll, t_fwe_ein, t_fwe_aus, t_fwe_zirk, flow_l_min, fws_pwm * 100.0f, zirk_on, nn_steps,
            t_koll, t_sol_vl, sol->kol_pwm * 100.0f, sol->hk_pwm * 100.0f, outputs[OUT_SOL_FG_V] > 0.5f,
            t_sp_ko, t_sp_ku, t_sp_r1, t_sp_r2,
            hg1->active, hg1->target_vl, t_hg1_vl, t_hg1_rl, hg1->pump_pwm * 100.0f, hg1->mixer_dir,
            hg2->active, hg2->target_vl, t_hg2_vl, t_hg2_rl, hg2->pump_pwm * 100.0f, hg2->mixer_dir,
            t_aussen,
            party_active(), (unsigned)party_remaining_s(),
            wq->wq1_active, outputs[OUT_WQ1_AF] > 0.5f, t_wq1_vl, t_wq1_rl, wq->wq1_pump_pwm * 100.0f, wq->wq2_request, wq->wq1_lock_timer_s,
            cfg->wq1_min_ku, cfg->wq1_min_ko, wq1_profile ? "Wochenende" : "Werktage",
            wq1_window->on.hour, wq1_window->on.minute, wq1_window->off.hour, wq1_window->off.minute,
            cfg->wq2_min_ku, cfg->wq2_min_ko
        );
        for (int i = 0; i < SENS_COUNT; i++) {
            fprintf(fp, "%s{\"name\":\"%s\",\"value\":%.1f,\"correction\":%.1f,\"valid\":%s}",
                    i ? "," : "", sensor_names[i], temperatures[i], cfg->sensor_corr[i],
                    temperature_valid[i] ? "true" : "false");
        }
        fprintf(fp, "],\n  \"outputs\": [");
        for (int i = 0; i < OUT_COUNT; i++) {
            fprintf(fp, "%s{\"name\":\"%s\",\"kind\":\"%s\",\"value\":%.0f,\"mode\":%u}",
                    i ? "," : "", output_names[i], output_is_pump[i] ? "pump" : "switch",
                    output_is_pump[i] ? outputs[i] * 100.0f : outputs[i],
                    (unsigned)cfg->manual_mode[i]);
        }
        fprintf(fp,
            "]\n"
            "}\n"
        );
        fclose(fp);
        rename(JSON_STATUS_TMP, JSON_STATUS_FILE);
    }

    // 2. Alle 10 Sekunden (oder sofort beim Warmwasserzapfen): Zeile in Tages-CSV anhaengen
    static int csv_tick = 0;
    if (++csv_tick >= 10 || flow_l_min >= 0.2f) {
        csv_tick = 0;
        char csv_path[128];
        snprintf(csv_path, sizeof(csv_path), "%s/varmeco_%04d-%02d-%02d.csv",
                 CSV_LOG_DIR, tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday);

        bool is_new = (access(csv_path, F_OK) != 0);
        FILE *cfp = fopen(csv_path, "a");
        if (cfp) {
            if (is_new) {
                fprintf(cfp, "Zeit;Aussen;FWE_Soll;FWE_Ein;FWE_Aus;FWE_Zirk;Flow;FWS_PWM;Koll;SOL_VL;SP_KO;SP_KU;SP_R1;SP_R2;HG1_Soll;HG1_VL;HG2_Soll;HG2_VL;WQ1_VL;WQ1_PWM;WQ2_Req;VENT_FW;SOL_FG_V;WQ1_FG_V;WQ2_FG_V;HG1_RL;HG2_RL;WQ1_RL;PARTY;NN_Korr;FWS_PWM_IST\n");
            }
            fprintf(cfp, "%02d:%02d:%02d;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.0f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.0f;%d;%d;%d;%d;%d;%.1f;%.1f;%.1f;%d;%.2f;%.0f\n",
                    tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
                    t_aussen, t_fwe_soll, t_fwe_ein, t_fwe_aus, t_fwe_zirk, flow_l_min, fws_pwm * 100.0f,
                    t_koll, t_sol_vl, t_sp_ko, t_sp_ku, t_sp_r1, t_sp_r2,
                    hg1->target_vl, t_hg1_vl, hg2->target_vl, t_hg2_vl,
                    t_wq1_vl, wq->wq1_pump_pwm * 100.0f, wq->wq2_request,
                    outputs[OUT_VENT_FW] > 0.5f, outputs[OUT_SOL_FG_V] > 0.5f,
                    outputs[OUT_WQ1_FG_V] > 0.5f, outputs[OUT_WQ2_FG_V] > 0.5f,
                    t_hg1_rl, t_hg2_rl, t_wq1_rl, party_active(), nn_corr * 100.0f,
                    outputs[OUT_PUMP_FW] * 100.0f); /* wirklich ausgegeben, mit Mindestleistung */
            fclose(cfp);
            if (is_new) prune_csv_logs();
        }
    }
}
