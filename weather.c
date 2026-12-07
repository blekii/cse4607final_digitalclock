#include "weather.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/cyw43_arch.h"
#include "lwip/apps/http_client.h"

// wifi config and api
#if __has_include("wifi_config.h")
#include "wifi_config.h" // testing at home
#else
#define LOCAL_WIFI_SSID ""
#define LOCAL_WIFI_PASSWORD ""
#endif
#define WIFI_SSID       "wustl-guest-2.0" // for demo
#define WIFI_PASSWORD    NULL
#define WEATHER_HOST    "api.open-meteo.com"
#define WEATHER_PATH    "/v1/forecast?latitude=" WEATHER_LATITUDE "&longitude=" WEATHER_LONGITUDE \
                        "&current=temperature_2m,weather_code"

static bool wifi_started;
static char response[1024]; // api response
static size_t response_len;

// the main loop uses the lwip lock to share these flags with the callbacks
static bool request_busy;
static bool new_data;
static bool fetch_failed;
static struct weather_data latest;

// tell the pico's wi-fi driver to join in the background
static int join_wifi(void) {
    // use the local config when it has a network name
    const char *ssid;
    const char *password;
    if (LOCAL_WIFI_SSID[0] != '\0') {
        ssid = LOCAL_WIFI_SSID;
        password = LOCAL_WIFI_PASSWORD;
    } else {
        ssid = WIFI_SSID;
        password = WIFI_PASSWORD;
    }
    // choose open auth for a network without a password
    uint32_t auth = CYW43_AUTH_OPEN;
    if (password != NULL && password[0] != '\0') {
        auth = CYW43_AUTH_WPA2_AES_PSK;
    }
    return cyw43_arch_wifi_connect_async(ssid, password, auth);
    // cyw43_arch_wifi_connect_async
    // int cyw43_arch_wifi_connect_async (const char * ssid, const char * pw, uint32_t auth)
}

// read a number after a named field in the weather response
static bool read_number(const char *text, const char *key, float *value) {
    // find the field and move past the colon before its value
    const char *field = strstr(text, key);
    if (field == NULL) return false;
    const char *number = strchr(field + strlen(key), ':');
    if (number == NULL) return false;
    ++number;

    // strtof leaves end at the start if there was no number to read
    char *end;
    *value = strtof(number, &end);
    return end != number;
}

// collect the next piece of the response from lwip
static err_t on_data(void *arg, struct altcp_pcb *conn, struct pbuf *p, err_t err) {
    (void)arg;
    (void)err;
    if (p == NULL) return ERR_OK;

    // leave room for the null byte so the parser can use string functions
    size_t space = sizeof(response) - 1 - response_len;
    size_t n = p->tot_len;
    if (n > space) n = space;
    pbuf_copy_partial(p, response + response_len, (u16_t)n, 0);
    response_len += n;
    response[response_len] = '\0';

    // let lwip know that we are finished with this packet buffer
    altcp_recved(conn, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

// check the finished request and save a new weather reading if it worked
static void on_done(void *arg, httpc_result_t result, u32_t length,
                    u32_t http_status, err_t err) {
    (void)arg;
    (void)length;
    (void)err;

    request_busy = false;
    fetch_failed = true;
    if (result != HTTPC_RESULT_OK || http_status != 200) {
        printf("Weather download failed (result %d, HTTP status %lu).\n",
               (int)result, (unsigned long)http_status);
        return;
    }

    // look under "current" to skip entries that only describe the units
    const char *current = strstr(response, "\"current\"");
    float temp, code;
    if (current == NULL || !read_number(current, "\"temperature_2m\"", &temp) ||
        !read_number(current, "\"weather_code\"", &code)) {
        printf("Weather: couldn't understand the response.\n");
        return;
    }
    if (!(temp >= -100.0f && temp <= 70.0f && code >= 0.0f && code <= 99.0f)) {
        printf("Weather: couldn't understand the response.\n");
        return;
    }

    // round to the nearest tenth and leave the reading for the main loop
    float tenths = temp * 10.0f;
    if (temp < 0) {
        tenths -= 0.5f;
    } else {
        tenths += 0.5f;
    }
    latest.temp_c10 = (int)tenths;
    latest.code = (int)code;
    new_data = true;
    fetch_failed = false;
}

// start the wi-fi chip and begin joining the configured network
bool weather_init(void) {
    // ask the pico sdk to start the chip before using its wi-fi functions
    if (cyw43_arch_init() != 0) {
        printf("Wi-Fi chip failed to start.\n");
        return false;
    }
    wifi_started = true;
    cyw43_arch_enable_sta_mode();   // sta vs ap, station point allows US to connect to ROUTERS (ap for vice versa)

    // let the clock start even when the wifi network is unavailable
    return join_wifi() == 0;
}

// start one weather request once wi-fi has an ip address
bool weather_request(void) {
    static const httpc_connection_t settings = {.result_fn = on_done};
    if (!wifi_started) return false;

    // try joining again if the link is down or the last attempt failed
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    if (link != CYW43_LINK_UP) {
        if (link <= CYW43_LINK_DOWN) {
            printf("Wi-Fi not connected, reconnecting...\n");
            join_wifi();
        }
        return false;
    }

    // hold the sdk lock while preparing the next request
    cyw43_arch_lwip_begin();
    if (request_busy) {
        cyw43_arch_lwip_end();
        return false;
    }
    response_len = 0;
    response[0] = '\0';
    request_busy = true;

    // lwip looks up the server and calls on_data and on_done as the reply arrives
    err_t err = httpc_get_file_dns(WEATHER_HOST, 80, WEATHER_PATH, &settings, on_data, NULL, NULL);
    if (err != ERR_OK) {
        request_busy = false;
        fetch_failed = true;
    }
    cyw43_arch_lwip_end();

    if (err != ERR_OK) {
        printf("Weather download couldn't start (error %d).\n", (int)err);
        return false;
    }
    return true;
}

// give the main loop each new reading once
bool weather_get(struct weather_data *out) {
    if (!wifi_started) return false;
    // hold the sdk lock while copying the reading from the callback
    cyw43_arch_lwip_begin();
    bool ready = new_data;
    if (ready) {
        *out = latest;
        new_data = false;
    }
    cyw43_arch_lwip_end();
    return ready;
}

// pick an oled message for when there is no weather reading yet
const char *weather_status(void) {
    // show the wi-fi problem first if there is no connection
    if (!wifi_started) return "WIFI ERROR";
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    if (link < 0) return "WIFI ERROR";
    if (link != CYW43_LINK_UP) return "WIFI WAIT";

    // check under the sdk lock in case a request is finishing
    cyw43_arch_lwip_begin();
    bool failed = fetch_failed && !request_busy;
    cyw43_arch_lwip_end();
    if (failed) return "NO WEATHER";
    return "WEATHER WAIT";
}

// turn an open-meteo condition code into the label we display
const char *weather_description(int code) {
    switch (code) {
        case 0:                    return "Clear";
        case 1:                    return "Mostly clear";
        case 2:                    return "Partly cloudy";
        case 3:                    return "Cloudy";
        case 45: case 48:          return "Fog";
        case 51: case 53: case 55: return "Drizzle";
        case 56: case 57:          return "Freezing drizzle";
        case 61: case 63: case 65: return "Rain";
        case 66: case 67:          return "Freezing rain";
        case 71: case 73: case 75: return "Snow";
        case 77:                   return "Snow grains";
        case 80: case 81: case 82: return "Rain showers";
        case 85: case 86:          return "Snow showers";
        case 95:                   return "Thunderstorm";
        case 96: case 99:          return "Thunderstorm, hail";
        default:                   return "Unknown";
    }
}
