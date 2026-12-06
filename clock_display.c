#include "clock_display.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "hardware/i2c.h"

#define OLED_ADDRESS 0x3C // oled address on the i2c bus
#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_TIMEOUT_US 150000 // timeout for oled

// five columns per glyph, with the top pixel in bit zero
static const uint8_t font[][5] = {
    ['0' - ' '] = {0x3E, 0x51, 0x49, 0x45, 0x3E},
    ['1' - ' '] = {0x00, 0x42, 0x7F, 0x40, 0x00},
    ['2' - ' '] = {0x42, 0x61, 0x51, 0x49, 0x46},
    ['3' - ' '] = {0x21, 0x41, 0x45, 0x4B, 0x31},
    ['4' - ' '] = {0x18, 0x14, 0x12, 0x7F, 0x10},
    ['5' - ' '] = {0x27, 0x45, 0x45, 0x45, 0x39},
    ['6' - ' '] = {0x3C, 0x4A, 0x49, 0x49, 0x30},
    ['7' - ' '] = {0x01, 0x71, 0x09, 0x05, 0x03},
    ['8' - ' '] = {0x36, 0x49, 0x49, 0x49, 0x36},
    ['9' - ' '] = {0x06, 0x49, 0x49, 0x29, 0x1E},
    [':' - ' '] = {0x00, 0x36, 0x36, 0x00, 0x00},
    ['.' - ' '] = {0x00, 0x60, 0x60, 0x00, 0x00},
    ['-' - ' '] = {0x08, 0x08, 0x08, 0x08, 0x08},
    ['/' - ' '] = {0x20, 0x10, 0x08, 0x04, 0x02},
    [',' - ' '] = {0x00, 0x80, 0x60, 0x00, 0x00},
    ['A' - ' '] = {0x7E, 0x11, 0x11, 0x11, 0x7E},
    ['B' - ' '] = {0x7F, 0x49, 0x49, 0x49, 0x36},
    ['C' - ' '] = {0x3E, 0x41, 0x41, 0x41, 0x22},
    ['D' - ' '] = {0x7F, 0x41, 0x41, 0x22, 0x1C},
    ['E' - ' '] = {0x7F, 0x49, 0x49, 0x49, 0x41},
    ['F' - ' '] = {0x7F, 0x09, 0x09, 0x09, 0x01},
    ['G' - ' '] = {0x3E, 0x41, 0x49, 0x49, 0x7A},
    ['H' - ' '] = {0x7F, 0x08, 0x08, 0x08, 0x7F},
    ['I' - ' '] = {0x00, 0x41, 0x7F, 0x41, 0x00},
    ['J' - ' '] = {0x20, 0x40, 0x41, 0x3F, 0x01},
    ['K' - ' '] = {0x7F, 0x08, 0x14, 0x22, 0x41},
    ['L' - ' '] = {0x7F, 0x40, 0x40, 0x40, 0x40},
    ['M' - ' '] = {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    ['N' - ' '] = {0x7F, 0x02, 0x04, 0x08, 0x7F},
    ['O' - ' '] = {0x3E, 0x41, 0x41, 0x41, 0x3E},
    ['P' - ' '] = {0x7F, 0x09, 0x09, 0x09, 0x06},
    ['Q' - ' '] = {0x3E, 0x41, 0x51, 0x21, 0x5E},
    ['R' - ' '] = {0x7F, 0x09, 0x19, 0x29, 0x46},
    ['S' - ' '] = {0x46, 0x49, 0x49, 0x49, 0x31},
    ['T' - ' '] = {0x01, 0x01, 0x7F, 0x01, 0x01},
    ['U' - ' '] = {0x3F, 0x40, 0x40, 0x40, 0x3F},
    ['V' - ' '] = {0x1F, 0x20, 0x40, 0x20, 0x1F},
    ['W' - ' '] = {0x3F, 0x40, 0x38, 0x40, 0x3F},
    ['X' - ' '] = {0x63, 0x14, 0x08, 0x14, 0x63},
    ['Y' - ' '] = {0x07, 0x08, 0x70, 0x08, 0x07},
    ['Z' - ' '] = {0x61, 0x51, 0x49, 0x45, 0x43},
};

// pixel setup, one bit per pixel
static uint8_t frame[1 + OLED_WIDTH * OLED_HEIGHT / 8];

// send one block of bytes to the oled
static bool send_oled(const uint8_t *data, size_t length) {
    // false tells the pico sdk to send a stop at the end of this transfer
    int written = i2c_write_timeout_us(i2c0, OLED_ADDRESS, data, length, false, OLED_TIMEOUT_US);
    return written == (int)length;
}

// draw text into the frame buffer
static void draw_text(unsigned x, unsigned y, const char *text, unsigned scale) {
    // look up letters in the font table and fill the pixel
    for (unsigned letter = 0; text[letter] != '\0'; letter++) {
        unsigned left = x + letter * 6 * scale;
        if (left + 5 * scale > OLED_WIDTH) break;
        unsigned index = toupper((unsigned char)text[letter]) - ' ';
        if (index >= sizeof(font) / sizeof(font[0])) continue;
        // divide by scale to find the original font pixel
        for (unsigned dx = 0; dx < 5 * scale; ++dx) {
            uint8_t column = font[index][dx / scale];
            for (unsigned dy = 0; dy < 7 * scale && y + dy < OLED_HEIGHT; ++dy) {
                if (column & (1u << (dy / scale))) {
                    unsigned row = y + dy;
                    // the oled stores eight vertical pixels in each byte
                    unsigned page = row / 8;
                    unsigned bit = row % 8;
                    unsigned byte = 1 + page * OLED_WIDTH + left + dx;
                    frame[byte] |= 1u << bit;
                }
            }
        }
    }
}

// draw a fresh screen and send it to the ssd1306
void clock_display_show(const char *time, const char *period,
                        const char *temperature, const char *weather, const char *city) {
    static bool ready;
    static const uint8_t setup[] = {
        0x00, 0xAE,             // command stream, panel off
        0xD5, 0x80, 0xA8, 0x3F, // clock divider and 64 rows
        0xD3, 0x00, 0x40,       // offset and start line
        0x8D, 0x14, 0x20, 0x00, // charge pump and horizontal addressing
        0xA1, 0xC8, 0xDA, 0x12, // orientation and row configuration
        0x81, 0x7F, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6
    };
    static const uint8_t window[] = {
        0x00, 0x21, 0, OLED_WIDTH - 1, 0x22, 0, OLED_HEIGHT / 8 - 1
    };
    static const uint8_t on[] = {0x00, 0xAF};

    // start with blank screen
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x40;
    draw_text(4, 1, city, 1);
    draw_text(4, 12, time, 2);
    draw_text(104, 18, period, 1);
    draw_text(4, 32, temperature, 2);
    draw_text(4, 53, weather, 1);

    // set up the oled
    bool needs_setup = !ready;
    if (needs_setup) {
        if (!send_oled(setup, sizeof(setup))) return;
    }

    // write pixels
    ready = false;
    if (!send_oled(window, sizeof(window))) return;
    if (!send_oled(frame, sizeof(frame))) return;
    if (needs_setup) {
        if (!send_oled(on, sizeof(on))) return;
    }
    ready = true;
}
