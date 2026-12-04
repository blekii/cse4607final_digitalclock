#include "rtc.h"
#include <stdio.h>
#include <stdint.h>


#define DS_ADDR         0x68
#define REG_SECONDS     0x00
#define REG_STATUS      0x0F
#define LOST_POWER_FLAG 0x80
#define TIMEOUT         10000

static i2c_inst_t *rtc_i2c = NULL;

static int bcd_to_int(uint8_t value) {
    return (value >> 4) * 10 + (value & 0x0F);
}

static uint8_t int_to_bcd(int v) {
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

static bool read_regs(uint8_t reg, uint8_t *buf, int len) {
    if (i2c_write_timeout_us(rtc_i2c, DS_ADDR, &reg, 1, true, TIMEOUT) != 1) {
        return false;
    }
    return i2c_read_timeout_us(rtc_i2c, DS_ADDR, buf, len, false, TIMEOUT) == len;
}

static bool write_regs(const uint8_t *buf, int len) {
    return i2c_write_timeout_us(rtc_i2c, DS_ADDR, buf, len, false, TIMEOUT) == len;
}

bool rtc_read_time(struct clock_time *t) {
    uint8_t r[3];
    if (!read_regs(REG_SECONDS, r, 3)) return false;

    t->second = bcd_to_int(r[0] & 0x7F);
    t->minute = bcd_to_int(r[1] & 0x7F);
    if (r[2] & 0x40) {
        t->hour = bcd_to_int(r[2] & 0x1F) % 12;
        if (r[2] & 0x20) t->hour += 12;
    } else {
        t->hour = bcd_to_int(r[2] & 0x3F);
    }
    return t->hour < 24 && t->minute < 60 && t->second < 60;
}

bool rtc_set_time(const struct clock_time *t) {
    if (t->hour < 0 || t->hour > 23 || t->minute < 0 || t->minute > 59 ||
        t->second < 0 || t->second > 59) {
        return false;
    }

    uint8_t buf[4] = { REG_SECONDS, int_to_bcd(t->second),
                       int_to_bcd(t->minute), int_to_bcd(t->hour) };
    if (!write_regs(buf, 4)) return false;

    uint8_t status;
    if (!read_regs(REG_STATUS, &status, 1)) return false;
    uint8_t clear[2] = { REG_STATUS, (uint8_t)(status & ~LOST_POWER_FLAG) };
    return write_regs(clear, 2);
}

bool rtc_init_with_build_time(i2c_inst_t *i2c_port, const char *build_time) {
    rtc_i2c = i2c_port;

    uint8_t status;
    if (!read_regs(REG_STATUS, &status, 1)) {
        printf("RTC not found. Check wiring: SDA=GP4, SCL=GP5, VCC=3V3, GND.\n");
        return false;
    }

    if (status & LOST_POWER_FLAG) {
        struct clock_time t;
        if (sscanf(build_time, "%d:%d:%d", &t.hour, &t.minute, &t.second) == 3 &&
            rtc_set_time(&t)) {
            printf("RTC had lost power, so it was set to the build time.\n");
        }
    }
    return true;
}