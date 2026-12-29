#ifndef SENSOR_LIMITS_H
#define SENSOR_LIMITS_H

#include <stdbool.h>

/* Messbereich der KTY-Eingänge: darüber offener Eingang/Kabelbruch, darunter Kurzschluss */
#define SENSOR_SHORT_C  -20.0f
#define SENSOR_OPEN_C   104.0f

static inline bool sensor_temp_ok(float t) { return t >= SENSOR_SHORT_C && t <= SENSOR_OPEN_C; }

#endif // SENSOR_LIMITS_H
