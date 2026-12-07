#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "rtc.h"
#ifndef DESKTOP_DEMO
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "clock_display.h"
#include "weather.h"

// oled wiring: data on gp4, clock on gp5
#define I2C_SDA 4
#define I2C_SCL 5
#define OLED_BUS_HZ 100000

// gpio numbers
#define BUTTON_TIME 15
#define BUTTON_TEMP 14
#define BUTTON_DEBOUNCE_MS 30           // button debounce delay
#define TIME_HOLD_MS 2000               // how long to hold before entering time edit mode
#define BUTTON_POLL_MS 20               // polling interval for the buttons
#define WEATHER_EVERY_MS (10 * 60 * 1000) // fetch weather every 10 minutes
#define WEATHER_RETRY_MS (30 * 1000)     // retry after a failed fetch
#endif

// bools for buttons
static bool use_12_hour;
static bool use_fahrenheit;

// format time
static void format_time(const struct clock_time *time, char *text, size_t size,
                        const char **period) {
    *period = ""; // 24-hour mode
    if (time == NULL) {
        snprintf(text, size, "SET TIME");
        return;
    }

    // 12-hour time
    int hour = time->hour;
    if (use_12_hour) {
        if (hour < 12) {
            *period = "AM";
        } else {
            *period = "PM";
        }
        hour %= 12;
        if (hour == 0) hour = 12;
    }
    snprintf(text, size, "%02d:%02d:%02d", hour, time->minute, time->second);
}

#ifdef DESKTOP_DEMO
// run the clock controls in a terminal without a pico
int main(void) {
    unsigned demo_seconds = 13 * 3600 + 25 * 60; // seconds since midnight
    char command[32];
    puts("Laptop demo: n=next second, m=next minute, t=12/24h, u=C/F, q=quit");

    while (true) {
        // split the demo counter into hours, minutes, and seconds
        struct clock_time time = {
            .hour = demo_seconds / 3600,
            .minute = demo_seconds / 60 % 60,
            .second = demo_seconds % 60
        };
        char display[16];
        const char *period;
        format_time(&time, display, sizeof(display), &period);
        const char *temperature = "22.5 C";
        if (use_fahrenheit) temperature = "72.5 F";
        printf("%s %s | %s\n", display, period, temperature);

        // wait for a key and apply it to the next screen
        if (!fgets(command, sizeof(command), stdin)) break;
        switch (command[0]) {
            case 'n': demo_seconds = (demo_seconds + 1) % 86400; break;
            case 'm': demo_seconds = (demo_seconds + 60) % 86400; break;
            case 't': use_12_hour = !use_12_hour; break;
            case 'u': use_fahrenheit = !use_fahrenheit; break;
            case 'q': return 0;
            default: puts("Unknown command."); break;
        }
    }
    return 0;
}
#else
static bool have_weather;
static struct weather_data weather; // most recent successful api reading

// default local time every startup
static const struct clock_time startup_time = {
    .hour = 10,
    .minute = 10,
    .second = 0,
    .year = 2000,
    .month = 1,
    .day = 1
};

// show all the clock information
static void show_clock(const struct clock_time *time, bool editing_time) {
    char clock_text[16];
    const char *period;
    format_time(time, clock_text, sizeof(clock_text), &period);

    char temperature[20];
    char unit = 'C';
    if (use_fahrenheit) unit = 'F';
    const char *description;
    // weather
    if (have_weather) {
        int temp10 = weather.temp_c10;
        if (use_fahrenheit) temp10 = temp10 * 9 / 5 + 320;
        const char *sign = "";
        if (temp10 < 0) {
            sign = "-";
            temp10 = -temp10;
        }
        snprintf(temperature, sizeof(temperature), "%s%d.%d %c",
                 sign, temp10 / 10, temp10 % 10, unit);
        description = weather_description(weather.code); // weather.c turns the api code into words
    } else {
        // status while waiting for api
        snprintf(temperature, sizeof(temperature), "-- %c", unit);
        description = weather_status();
    }

    // clock_display.c draws the text and sends it to the oled over i2c
    const char *display_label = description;
    if (editing_time) display_label = "SET HOUR / MIN";
    clock_display_show(clock_text, period, temperature, display_label, WEATHER_CITY);
    const char *separator = "";
    if (*period != '\0') separator = " ";
    printf("%s%s%s | %s | %s\n", clock_text, separator, period, temperature, description);
}

// use sermon input to set the time over usb, debug only
static bool set_time_from_line(const char *line) {
    struct clock_time time;
    int consumed = 0;
    // try the full date first; %n lets us check that the whole line was used
    int fields = sscanf(line, "SET %4d-%2d-%2d %2d:%2d:%2d%n",
                        &time.year, &time.month, &time.day, &time.hour,
                        &time.minute, &time.second, &consumed);
    if (fields == 6 && consumed > 0 && line[consumed] == '\0') {
        return rtc_set_time(&time);
    }

    // for a time-only command, get today's date from rtc.c if the timer is running
    time = startup_time;
    rtc_read_time(&time);
    consumed = 0;
    fields = sscanf(line, "set %2d:%2d:%2d%n", &time.hour, &time.minute,
                    &time.second, &consumed);
    if (fields != 3 || consumed == 0 || line[consumed] != '\0') return false;
    return rtc_set_time(&time);
}

// debug with sermon
static bool handle_serial_input(void) {
    static char line[32];
    static size_t length; // characters saved so far, even across loop passes
    static bool too_long; // ignore a line that would overflow the buffer
    bool clock_set = false;

    // read usb input without waiting for a line to arrive
    for (size_t i = 0; i < sizeof(line); ++i) {
        int c = getchar_timeout_us(0);
        if (c < 0) break;
        // send a complete line to the parser when enter arrives
        if (c == '\r' || c == '\n') {
            if (length > 0 || too_long) {
                line[length] = '\0';
                if (!too_long && set_time_from_line(line)) {
                    puts("Time set over USB (debug).");
                    clock_set = true;
                } else {
                    puts("Use SET YYYY-MM-DD HH:MM:SS or set HH:MM:SS (24-hour local time).");
                }
            }
            length = 0;
            too_long = false;
        } else if ((c == '\b' || c == 127) && !too_long) {
            // some serial monitors send delete (127) for backspace
            if (length > 0) --length;
        } else if (length < sizeof(line) - 1) {
            line[length++] = (char)c;
        } else {
            too_long = true;
        }
    }
    return clock_set;
}

enum button_event { BUTTON_NONE, BUTTON_TAP, BUTTON_HOLD };

// button state tracker
struct button_state {
    bool raw_pressed; 
    bool pressed;
    bool held; 
    uint32_t changed_at;
    uint32_t pressed_at;  
};

// button state reader
static enum button_event read_button(struct button_state *button, uint pin,
                                     uint32_t now_ms, bool allow_hold) {
    // the button pulls the input low when pressed
    bool pressed = !gpio_get(pin);
    if (pressed != button->raw_pressed) {
        button->raw_pressed = pressed;
        button->changed_at = now_ms;
    }
    // wait for the input to settle before accepting a press or release
    uint32_t steady_ms = now_ms - button->changed_at;
    if (pressed != button->pressed && steady_ms >= BUTTON_DEBOUNCE_MS) {
        button->pressed = pressed;
        if (!pressed) {
            if (button->held) return BUTTON_NONE;
            return BUTTON_TAP;
        }
        button->pressed_at = now_ms;
        button->held = false;
    }
    // report the hold once; releasing after a hold does not count as a tap
    uint32_t pressed_ms = now_ms - button->pressed_at;
    if (allow_hold && button->pressed && pressed && !button->held && pressed_ms >= TIME_HOLD_MS) {
        button->held = true;
        return BUTTON_HOLD;
    }
    return BUTTON_NONE;
}

// main that starts the pico hardwares
int main(void) {
    stdio_init_all();

    // i2c is for the oled; the rtc is inside the pico
    i2c_init(i2c0, OLED_BUS_HZ);
    gpio_set_function(I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA);
    gpio_pull_up(I2C_SCL);

    // the pull-ups keep each button input high until it is pressed to ground
    gpio_init(BUTTON_TIME);
    gpio_set_dir(BUTTON_TIME, GPIO_IN);
    gpio_pull_up(BUTTON_TIME);
    gpio_init(BUTTON_TEMP);
    gpio_set_dir(BUTTON_TEMP, GPIO_IN);
    gpio_pull_up(BUTTON_TEMP);

    // rtc.c starts the timer at 10:10 only if there is no time to read
    struct clock_time now;
    bool have_time = rtc_read_time(&now);
    if (!have_time) {
        if (rtc_set_time(&startup_time)) {
            have_time = rtc_read_time(&now);
        }
    }
    if (have_time) {
        show_clock(&now, false);
    } else {
        show_clock(NULL, false);
    }

    // weather.c starts wi-fi in the background and handles the api request
    weather_init();
    weather_request();
    uint32_t last_weather_ms = to_ms_since_boot(get_absolute_time()); // last request attempt
    uint32_t last_second = last_weather_ms / 1000; // uptime second used for redraws
    struct button_state time_button = {0};
    struct button_state temp_button = {0};
    struct clock_time edited_time; // button edits stay here until they are saved
    bool editing_time = false;

    while (true) {
        uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        bool needs_redraw = handle_serial_input();
        if (needs_redraw) editing_time = false;
        uint32_t second = now_ms / 1000;
        if (second != last_second) {
            last_second = second;
            if (!editing_time) needs_redraw = true;
        }

        // get weather
        uint32_t weather_wait = WEATHER_RETRY_MS;
        if (have_weather) weather_wait = WEATHER_EVERY_MS;
        if (now_ms - last_weather_ms >= weather_wait) {
            weather_request();
            last_weather_ms = now_ms;
        }
        if (weather_get(&weather)) {
            have_weather = true;
            needs_redraw = true;
        }

        // edit time func
        enum button_event time_event = read_button(&time_button, BUTTON_TIME, now_ms, true);
        enum button_event temp_event = read_button(&temp_button, BUTTON_TEMP, now_ms, false);
        if (time_event == BUTTON_HOLD) {
            if (editing_time) {
                // get the current date from rtc.c in case midnight passed while editing
                if (!rtc_read_time(&now)) now = edited_time;
                now.hour = edited_time.hour;
                now.minute = edited_time.minute;
                now.second = 0;
                if (rtc_set_time(&now)) editing_time = false; // save through rtc.c
            } else {
                edited_time = startup_time;
                rtc_read_time(&edited_time); // start from the rtc's current time, if set
                edited_time.second = 0;
                editing_time = true;
            }
            needs_redraw = true;
        } else {
            // time button changes hours
            if (time_event == BUTTON_TAP) {
                if (editing_time) edited_time.hour = (edited_time.hour + 1) % 24;
                else use_12_hour = !use_12_hour;
                needs_redraw = true;
            }
            // temp button changes minutes
            if (temp_event == BUTTON_TAP) {
                if (editing_time) edited_time.minute = (edited_time.minute + 1) % 60;
                else use_fahrenheit = !use_fahrenheit;
                needs_redraw = true;
            }
        }

        // display clock while editing
        if (needs_redraw) {
            if (editing_time) {
                show_clock(&edited_time, true);
            } else if (rtc_read_time(&now)) {
                show_clock(&now, false);
            } else {
                show_clock(NULL, false);
            }
        }
        sleep_ms(BUTTON_POLL_MS);
    }
}
#endif
