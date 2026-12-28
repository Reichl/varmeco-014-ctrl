#define _GNU_SOURCE
#include "clock_control.h"

#include <stdint.h>
#include <sys/time.h>

bool clock_get_local_time(struct tm *local_time) {
    time_t now = time(NULL);
    return now != (time_t)-1 && localtime_r(&now, local_time) != NULL;
}

static int days_in_month(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int full_year = year + 1900;
    if (month == 1 && (full_year % 4 == 0) &&
        (full_year % 100 != 0 || full_year % 400 == 0)) return 29;
    return days[month];
}

void clock_adjust_local_time(struct tm *local_time, ClockField field, int delta) {
    switch (field) {
        case CLOCK_FIELD_YEAR:
            if (local_time->tm_year + delta >= 70) local_time->tm_year += delta;
            break;
        case CLOCK_FIELD_MONTH: {
            int month = local_time->tm_year * 12 + local_time->tm_mon + delta;
            if (month < 70 * 12) month = 70 * 12;
            local_time->tm_year = month / 12;
            local_time->tm_mon = month % 12;
            break;
        }
        case CLOCK_FIELD_DAY: {
            int max_day = days_in_month(local_time->tm_year, local_time->tm_mon);
            local_time->tm_mday += delta;
            if (local_time->tm_mday < 1) local_time->tm_mday = max_day;
            if (local_time->tm_mday > max_day) local_time->tm_mday = 1;
            break;
        }
        case CLOCK_FIELD_HOUR: {
            int hour = (local_time->tm_hour + delta) % 24;
            local_time->tm_hour = hour < 0 ? hour + 24 : hour;
            break;
        }
        case CLOCK_FIELD_MINUTE: {
            int minute = (local_time->tm_min + delta) % 60;
            local_time->tm_min = minute < 0 ? minute + 60 : minute;
            break;
        }
    }

    int max_day = days_in_month(local_time->tm_year, local_time->tm_mon);
    if (local_time->tm_mday > max_day) local_time->tm_mday = max_day;
    if (local_time->tm_mday < 1) local_time->tm_mday = 1;
    local_time->tm_sec = 0;
    local_time->tm_isdst = -1;
}

bool clock_set_local_time(const struct tm *local_time) {
    struct tm adjusted = *local_time;
    adjusted.tm_isdst = -1;
    time_t timestamp = mktime(&adjusted);
    if (timestamp == (time_t)-1) return false;

    struct timespec now = {.tv_sec = timestamp, .tv_nsec = 0};
    return clock_settime(CLOCK_REALTIME, &now) == 0;
}

bool clock_adjust_system_time(ClockField field, int delta) {
    struct tm local_time;
    if (!clock_get_local_time(&local_time)) return false;
    clock_adjust_local_time(&local_time, field, delta);
    return clock_set_local_time(&local_time);
}
