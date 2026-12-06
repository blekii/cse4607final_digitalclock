#ifndef WEATHER_H
#define WEATHER_H

#include <stdbool.h>

// update all three together when changing the weather location
#define WEATHER_CITY "St. Louis"
#define WEATHER_LATITUDE "38.62"
#define WEATHER_LONGITUDE "-90.19"

struct weather_data {
    int temp_c10; // temperature in tenths of a degree celsius
    int code;     // weather condition number from the api
};

bool weather_init(void);
bool weather_request(void);
bool weather_get(struct weather_data *out);
const char *weather_status(void);
const char *weather_description(int code);
#endif
