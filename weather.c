#include "weather.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/cyw43_arch.h"
#include "lwip/apps/http_client.h"

#define WIFI_SSID       "wustl-2.0"
#define WIFI_PASSWORD    NULL
#define LATITUDE        "38.62"
#define LONGITUDE       "-90.19"

#define WEATHER_HOST    "api.open-meteo.com"
#define WEATHER_PATH    "/v1/forecast?latitude=" LATITUDE "&longitude=" LONGITUDE "&current=temperature_2m,weather_code"

static bool wifi_started = false;
static char response[1024];
static size_t response_len = 0;
static httpc_connection_t settings;

static volatile bool request_busy = false;
static volatile bool new_data = false;
static struct weather_data latest;

static bool read_number(const char *text, const char *key, float *value){
    const char *p = strstr(text, key);
    p += strlen(key);
    while(*p == ' ' || *p == ';') p++;
    char *end;
    *value = strtof(p, &end);
    return end != p;
}

static err_t on_data(void *arg, struct altcp_pcb *conn, struct pbuf *p, err_t err) {
    (void)arg;
    (void)err;
    if (p == NULL) return ERR_OK;

    size_t space = sizeof(response) - 1 - response_len;
    size_t n = p->tot_len < space ? p->tot_len : space;
    pbuf_copy_partial(p, response + response_len, (u16_t)n, 0);
    response_len += n;
    response[response_len] = '\0';

    altcp_recved(conn, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void on_done(void *arg, httpc_result_t result, u32_t length,
                    u32_t http_status, err_t err) {
    (void)arg;
    (void)length;
    (void)err;

    if (result == HTTPC_RESULT_OK && http_status == 200) {
        const char *current = strstr(response, "\"current\"");
        float temp, code;
        if (current != NULL &&
            read_number(current, "\"temperature_2m\"", &temp) &&
            read_number(current, "\"weather_code\"", &code)) {
            latest.temp_c10 = (int)(temp * 10.0f + (temp < 0 ? -0.5f : 0.5f));
            latest.code = (int)code;
            new_data = true;
        } else {
            printf("Weather: couldn't understand the response.\n");
        }
    } else {
        printf("Weather download failed (result %d, HTTP status %lu).\n",
               (int)result, (unsigned long)http_status);
    }
    request_busy = false;
}

bool weather_init(void) {
    if (cyw43_arch_init() != 0) {
        printf("Wi-Fi chip failed to start.\n");
        return false;
    }
    wifi_started = true;
    cyw43_arch_enable_sta_mode();

    printf("Connecting to Wi-Fi \"%s\"...\n", WIFI_SSID);
    if (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD,
                                           CYW43_AUTH_WPA2_AES_PSK, 30000) != 0) {
        printf("Wi-Fi connection failed. Check the name and password.\n");
        return false;
    }
    printf("Wi-Fi connected.\n");
    return true;
}

bool weather_request(void) {
    if (!wifi_started || request_busy) return false;

    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    if (link != CYW43_LINK_UP) {
        if (link <= CYW43_LINK_DOWN) {   // disconnected or failed: try again
            printf("Wi-Fi not connected, reconnecting...\n");
            cyw43_arch_wifi_connect_async(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK);
        }
        return false;
    }

    response_len = 0;
    response[0] = '\0';
    memset(&settings, 0, sizeof(settings));
    settings.result_fn = on_done;
    request_busy = true;

    cyw43_arch_lwip_begin();
    err_t err = httpc_get_file_dns(WEATHER_HOST, 80, WEATHER_PATH, &settings, on_data, NULL, NULL);
    cyw43_arch_lwip_end();

    if (err != ERR_OK) {
        request_busy = false;
        printf("Weather download couldn't start (error %d).\n", (int)err);
        return false;
    }
    return true;
}

bool weather_get(struct weather_data *out) {
    if (!new_data) return false;
    *out = latest;
    new_data = false;
    return true;
}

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