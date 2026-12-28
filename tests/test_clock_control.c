#include "clock_control.h"

#include <assert.h>

int main(void) {
    struct tm value = {
        .tm_year = 124,
        .tm_mon = 1,
        .tm_mday = 29,
        .tm_hour = 23,
        .tm_min = 59,
        .tm_sec = 42
    };

    clock_adjust_local_time(&value, CLOCK_FIELD_YEAR, 1);
    assert(value.tm_year == 125 && value.tm_mon == 1 && value.tm_mday == 28);

    value.tm_year = 124;
    value.tm_mon = 0;
    value.tm_mday = 31;
    clock_adjust_local_time(&value, CLOCK_FIELD_MONTH, 1);
    assert(value.tm_year == 124 && value.tm_mon == 1 && value.tm_mday == 29);

    value.tm_mday = 1;
    clock_adjust_local_time(&value, CLOCK_FIELD_DAY, -1);
    assert(value.tm_mday == 29);

    value.tm_hour = 23;
    clock_adjust_local_time(&value, CLOCK_FIELD_HOUR, 1);
    assert(value.tm_hour == 0);

    value.tm_min = 0;
    clock_adjust_local_time(&value, CLOCK_FIELD_MINUTE, -1);
    assert(value.tm_min == 59);
    assert(value.tm_sec == 0);
    return 0;
}
