#ifndef WEATHER_H
#define WEATHER_H

#include <stdbool.h>

struct weather_data {
    int temp_c10; //temperature in tenths of a degree (C)
    int code;
};

bool weather_init(void);
bool weather_request(void);
bool weather_get(struct weather_data *out);
const char *weather_description(int code);
#endif