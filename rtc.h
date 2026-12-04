#ifndef RTC_H
#define RTC_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/i2c.h"

struct clock_time {
    int hour;
    int minute;
    int second;
};

#define rtc_init(i2c_port) rtc_init_with_build_time((i2c_port), __TIME__)

bool rtc_read_time(struct clock_time *t);
bool rtc_set_time(const struct clock_time *t);
bool rtc_init_with_build_time(i2c_inst_t *i2c_port, const char *build_time);

#endif