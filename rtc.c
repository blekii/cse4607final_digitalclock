#include "rtc.h"
#include "pico/aon_timer.h"

// read date and time from the pico's built-in timer
bool rtc_read_time(struct clock_time *t) {
    // use calendar in case we need date too eventually
    struct tm calendar;
    // check if timer is running
    if (!aon_timer_is_running()) return false;
    if (!aon_timer_get_time_calendar(&calendar)) return false;

    // struct for time
    t->hour = calendar.tm_hour;
    t->minute = calendar.tm_min;
    t->second = calendar.tm_sec;
    t->year = calendar.tm_year + 1900;
    t->month = calendar.tm_mon + 1;
    t->day = calendar.tm_mday;
    return true;
}

// set the pico timer from a normal date and 24-hour time
bool rtc_set_time(const struct clock_time *t) {
    static const int days_in_month[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    // validate d and t
    if (t->year < 2000 || t->year > 2099) return false;
    if (t->month < 1 || t->month > 12) return false;

    int last_day = days_in_month[t->month - 1];
    if (t->month == 2 && t->year % 4 == 0) last_day++;
    if (t->day < 1 || t->day > last_day) return false;
    if (t->hour < 0 || t->hour > 23) return false;
    if (t->minute < 0 || t->minute > 59) return false;
    if (t->second < 0 || t->second > 59) return false;

    // convert to calendar format
    struct tm calendar = {
        .tm_hour = t->hour,
        .tm_min = t->minute,
        .tm_sec = t->second,
        .tm_year = t->year - 1900,
        .tm_mon = t->month - 1,
        .tm_mday = t->day,
        .tm_isdst = 0
    };
    // use the pico sdk to start the timer or update it if it is already running
    if (aon_timer_is_running()) return aon_timer_set_time_calendar(&calendar);
    return aon_timer_start_calendar(&calendar);
}
