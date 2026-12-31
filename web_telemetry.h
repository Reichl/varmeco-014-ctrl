#ifndef WEB_TELEMETRY_H
#define WEB_TELEMETRY_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "solar.h"
#include "heating.h"
#include "heat_sources.h"
#include "hal_odroid.h"

/* Dateipfade für Live-JSON im RAM (/run) und dauerhafte Tages-CSV-Logs (/var/log) */
#define JSON_STATUS_FILE "/run/varmeco_status.json"
#define JSON_STATUS_TMP  "/run/varmeco_status.tmp"
#define CSV_LOG_DIR      "/var/log/varmeco"

/* Initialisierung des Log-Verzeichnisses sowie 1-Sekunden-Export für Web-Dashboard und Langzeit-Logging */
void telemetry_init(void);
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
                         const float outputs[OUT_COUNT]);

#endif // WEB_TELEMETRY_H
