#ifndef CLOCK_CONTROL_H
#define CLOCK_CONTROL_H

#include <stdbool.h>
#include <time.h>

typedef enum {
    CLOCK_FIELD_YEAR,
    CLOCK_FIELD_MONTH,
    CLOCK_FIELD_DAY,
    CLOCK_FIELD_HOUR,
    CLOCK_FIELD_MINUTE
} ClockField;

bool clock_get_local_time(struct tm *local_time);
void clock_adjust_local_time(struct tm *local_time, ClockField field, int delta);
bool clock_set_local_time(const struct tm *local_time);
bool clock_adjust_system_time(ClockField field, int delta);

#endif
