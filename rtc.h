#ifndef RTC_H
#define RTC_H

#include <stdbool.h>

// struct for time
struct clock_time {
    int hour;
    int minute;
    int second;
    int year;
    int month;
    int day;
};

bool rtc_read_time(struct clock_time *t);
bool rtc_set_time(const struct clock_time *t);

#endif
