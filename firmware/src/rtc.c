/* rtc.c - PCF8563 / BM8563 over bit-banged I2C, and time keeping between reads (rtc.h). */
#include <string.h>
#include "rtc.h"

#define ADDR_W 0xA2u
#define ADDR_R 0xA3u
#define HALF   5u                        /* us: half an SCL period, ~100 kHz */

static const rtc_hal_t *hal;
static rtc_time_t base;                  /* chip time at base_ms */
static uint32_t base_ms, last_read_ms;
static int base_ok, have_chip, inited;

/* ---------------------------------------------------------------- I2C */
static void i2c_start(void)
{
    hal->sda(1);
    hal->scl(1);
    hal->delay_us(HALF);
    hal->sda(0);
    hal->delay_us(HALF);
    hal->scl(0);
    hal->delay_us(HALF);
}

static void i2c_stop(void)
{
    hal->sda(0);
    hal->delay_us(HALF);
    hal->scl(1);
    hal->delay_us(HALF);
    hal->sda(1);
    hal->delay_us(HALF);
}

static int i2c_write(uint8_t b)          /* 1 = ACK */
{
    int ack;
    for (int i = 7; i >= 0; i--) {
        hal->sda((b >> i) & 1);
        hal->delay_us(HALF);
        hal->scl(1);
        hal->delay_us(HALF);
        hal->scl(0);
    }
    hal->sda(1);                         /* release for the ACK */
    hal->delay_us(HALF);
    hal->scl(1);
    hal->delay_us(HALF);
    ack = !hal->sda_in();
    hal->scl(0);
    return ack;
}

static uint8_t i2c_read(int ack)
{
    uint8_t b = 0;
    hal->sda(1);
    for (int i = 0; i < 8; i++) {
        hal->delay_us(HALF);
        hal->scl(1);
        hal->delay_us(HALF);
        b = (uint8_t)(b << 1 | (hal->sda_in() ? 1 : 0));
        hal->scl(0);
    }
    hal->sda(ack ? 0 : 1);
    hal->delay_us(HALF);
    hal->scl(1);
    hal->delay_us(HALF);
    hal->scl(0);
    hal->sda(1);
    return b;
}

static int regs_read(uint8_t reg, uint8_t *buf, int n)
{
    int ok;
    i2c_start();
    ok = i2c_write(ADDR_W) && i2c_write(reg);
    if (ok) {
        i2c_start();                     /* repeated start */
        ok = i2c_write(ADDR_R);
        for (int i = 0; ok && i < n; i++) buf[i] = i2c_read(i < n - 1);
    }
    i2c_stop();
    return ok;
}

static int regs_write(uint8_t reg, const uint8_t *buf, int n)
{
    int ok;
    i2c_start();
    ok = i2c_write(ADDR_W) && i2c_write(reg);
    for (int i = 0; ok && i < n; i++) ok = i2c_write(buf[i]);
    i2c_stop();
    return ok;
}

/* ---------------------------------------------------------------- registers <-> time */
static uint8_t from_bcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 15)); }
static uint8_t to_bcd(uint8_t v) { return (uint8_t)((v / 10) << 4 | v % 10); }

static int days_in_month(int month, int year)
{
    static const uint8_t d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && year % 4 == 0) return 29;   /* 2000-2099: every 4th year (2000 is a leap year) */
    return d[(month - 1) % 12];
}

int rtc_valid(const rtc_time_t *t)
{
    return t->sec < 60 && t->min < 60 && t->hour < 24 && t->wday < 7 && t->month >= 1 && t->month <= 12 &&
           t->year < 100 && t->day >= 1 && t->day <= days_in_month(t->month, t->year);
}

int rtc_read(rtc_time_t *t)
{
    uint8_t r[7];
    if (!hal) return RTC_NO_CHIP;
    if (!regs_read(0x02, r, 7)) return RTC_NO_CHIP;
    t->sec = from_bcd(r[0] & 0x7F);
    t->min = from_bcd(r[1] & 0x7F);
    t->hour = from_bcd(r[2] & 0x3F);
    t->day = from_bcd(r[3] & 0x3F);
    t->wday = r[4] & 0x07;
    t->month = from_bcd(r[5] & 0x1F);
    t->year = from_bcd(r[6]);
    if ((r[0] & 0x80) || !rtc_valid(t)) return RTC_NOT_SET;
    return RTC_OK;
}

int rtc_write(const rtc_time_t *t)
{
    uint8_t r[7], zero = 0;
    rtc_time_t back;
    if (!rtc_valid(t)) return RTC_BAD;
    if (!hal) return RTC_NO_CHIP;
    r[0] = to_bcd(t->sec);               /* VL = 0: the time is valid from now on */
    r[1] = to_bcd(t->min);
    r[2] = to_bcd(t->hour);
    r[3] = to_bcd(t->day);
    r[4] = t->wday;
    r[5] = to_bcd(t->month);             /* century bit 0 = 20xx */
    r[6] = to_bcd(t->year);
    if (!regs_write(0x00, &zero, 1) || !regs_write(0x02, r, 7)) return RTC_NO_CHIP;
    if (rtc_read(&back) != RTC_OK || back.min != t->min || back.hour != t->hour || back.day != t->day ||
        back.month != t->month || back.year != t->year) {
        return RTC_VERIFY;
    }
    return RTC_OK;
}

/* ---------------------------------------------------------------- calendar */
uint32_t rtc_days(const rtc_time_t *t)
{
    uint32_t d = (uint32_t)t->year * 365u + (t->year + 3u) / 4u;  /* leap days before this year (2000 counts) */
    for (int m = 1; m < t->month; m++) d += (uint32_t)days_in_month(m, t->year);
    return d + t->day - 1u;
}

void rtc_add_seconds(rtc_time_t *t, uint32_t s)
{
    uint32_t tod = (uint32_t)t->hour * 3600u + t->min * 60u + t->sec + s;
    uint32_t days = tod / 86400u;
    tod %= 86400u;
    t->hour = (uint8_t)(tod / 3600u);
    t->min = (uint8_t)(tod / 60u % 60u);
    t->sec = (uint8_t)(tod % 60u);
    t->wday = (uint8_t)((t->wday + days) % 7u);
    while (days--) {
        if (++t->day > days_in_month(t->month, t->year)) {
            t->day = 1;
            if (++t->month > 12) {
                t->month = 1;
                t->year = (uint8_t)((t->year + 1) % 100);
            }
        }
    }
}

/* ---------------------------------------------------------------- keeping time */
static void resync(uint32_t now_ms)
{
    rtc_time_t t;
    int st = rtc_read(&t);
    last_read_ms = now_ms;
    have_chip = st != RTC_NO_CHIP;
    base_ok = st == RTC_OK;
    if (base_ok) {
        base = t;
        base_ms = now_ms;
    }
}

void rtc_init(const rtc_hal_t *h, uint32_t now_ms)
{
    hal = h;
    inited = 1;
    resync(now_ms);
}

void rtc_poll(uint32_t now_ms, int idle)
{
    if (inited && idle && now_ms - last_read_ms >= RTC_RESYNC_MS) resync(now_ms);
}

int rtc_now(uint32_t now_ms, rtc_time_t *t)
{
    if (!base_ok) return 0;
    *t = base;
    rtc_add_seconds(t, (now_ms - base_ms) / 1000u);
    return 1;
}

static void reply(uint8_t cmd, const uint8_t *p, uint8_t n)
{
    uint8_t rep[64];
    memset(rep, 0, sizeof rep);
    rep[0] = 5;
    rep[1] = cmd;
    rep[2] = n;
    memcpy(rep + 4, p, n);
    if (hal && hal->send_report) hal->send_report(rep);
}

int rtc_handle_report(const uint8_t *rep, uint32_t len, uint32_t now_ms)
{
    uint8_t out[8] = {0};
    rtc_time_t t;
    if (len < 4 || rep[0] != 5 || (rep[1] != 0x26 && rep[1] != 0x27) || !inited) return 0;
    if (rep[1] == 0x26) {
        if (rtc_now(now_ms, &t)) {
            out[1] = t.sec; out[2] = t.min; out[3] = t.hour; out[4] = t.day; out[5] = t.wday; out[6] = t.month;
            out[7] = t.year;
        } else {
            out[0] = have_chip ? RTC_NOT_SET : RTC_NO_CHIP;
        }
        reply(0x26, out, 8);
        return 1;
    }
    if (len < 11) {
        out[0] = RTC_BAD;
    } else {
        t.sec = rep[4]; t.min = rep[5]; t.hour = rep[6]; t.day = rep[7]; t.wday = rep[8]; t.month = rep[9];
        t.year = rep[10];
        out[0] = (uint8_t)rtc_write(&t);
        if (out[0] != RTC_BAD) resync(now_ms);    /* keep time from what the chip now says */
    }
    reply(0x27, out, 1);
    return 1;
}
