#ifndef HAL_ODROID_H
#define HAL_ODROID_H

#include <stdint.h>
#include <stdbool.h>

/* Indizes aller 18 KTY-Temperatursensoren entsprechend der Reihenfolge in s_tz_names */
typedef enum {
    SENS_FWE_EIN = 0, SENS_FWE_AUS, SENS_FWE_ZIRK, // Schnelle FWS-Sensoren (20ms)
    SENS_WQ1_VL, SENS_WQ1_RL,                      // Wärmequelle 1
    SENS_WQ2_VL, SENS_WQ2_RL,                      // Wärmequelle 2
    SENS_HG1_VL, SENS_HG1_RL,                      // Heizkreis 1
    SENS_HG2_VL, SENS_HG2_RL,                      // Heizkreis 2
    SENS_AUSSEN,                                   // Außentemperatur
    SENS_SOL_KOLL, SENS_SOL_VL,                    // Solar
    SENS_SP_KO, SENS_SP_KU, SENS_SP_R1, SENS_SP_R2,// Pufferspeicher
    SENS_COUNT
} SensorId;

/* Kanäle für die 1-Hz-Wellenpaket-PWM auf dem I2C-Port-Expander TCA6424 (0x23) */
typedef enum {
    SSR_PUMP_FW = 0,
    SSR_SOL_KOL_P,
    SSR_SOL_HK_P,
    SSR_HG1_P,
    SSR_HG2_P,
    SSR_WQ1_P,
    SSR_WQ1_FG_V,
    SSR_WQ2_P,
    SSR_WQ2_FG_V,
    SSR_WQ2_RLA_P,
    SSR_COUNT
} SsrChannel;

/* Hardware-Abstraktionsschicht: Zeitbasis, Initialisierung, Sensorik und PWM-Steuerung */
uint64_t get_time_ns(void);
bool     hal_init_all(void);
void     hal_cleanup_all(void);
void     hal_set_ssr_duty(SsrChannel ch, float duty);
float    hal_get_temp(SensorId id);
bool     hal_get_temp_valid(SensorId id);
float    hal_get_output_value(uint8_t output_id);
void     hal_update_fast_sensors(void);
void     hal_update_slow_sensors(void);

/* POSIX-Hintergrund-Threads für SSR-Wellenpaketsteuerung und PPS-Durchflussmessung */
void*    ssr_pwm_thread(void* arg);
void*    pps_flow_thread(void* arg);

#endif // HAL_ODROID_H
