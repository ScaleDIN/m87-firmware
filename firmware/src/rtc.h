#ifndef RTC_H
#define RTC_H
/* rtc - the M87's PCF8563 / BM8563 real-time clock (I2C address 0x51 on PC5 = SCL, PC6 = SDA; HARDWARE_MAP.md),
 * plus the time keeping between reads (portable C99, host-tested against a modelled chip in kb_sim.c).
 *
 * I2C is bit-banged at ~100 kHz: SCL is driven (as stock), SDA is open-drain (driven low or released to a
 * pull-up), so neither side can fight the other. Registers used: 0x00 control 1 (written 0 = clock running, as
 * stock), 0x02-0x08 seconds .. years (BCD; seconds bit 7 = VL "clock integrity lost", month bit 7 = century).
 * Nothing else on the chip is touched.
 *
 * A read takes ~1.5 ms with the CPU busy, so the keyboard reads the chip at boot, after a set and then once an
 * hour while no key is held, and counts seconds with the system timer in between (rtc_now).
 *
 * USB commands (OTA HID interface, [5][cmd][len][0][payload], keyboard mode only), handled by rtc_handle_report:
 *   0x26 TIME_GET  ->  [status][sec][min][hour][day][wday][month][year - 2000]   (binary, wday 0 = Sunday)
 *   0x27 TIME_SET  [sec][min][hour][day][wday][month][year - 2000]  ->  [status]  (written, then read back)
 *   status: 0 ok, 1 no clock chip (no answer), 2 the chip's time is not valid (never set / lost), 3 bad value,
 *           4 read-back differs */
#include <stdint.h>

typedef struct {
    uint8_t sec, min, hour;          /* 0-59, 0-59, 0-23 */
    uint8_t day, wday, month;        /* 1-31, 0-6 (0 = Sunday), 1-12 */
    uint8_t year;                    /* 0-99 = 2000-2099 */
} rtc_time_t;

typedef struct {
    void    (*scl)(int high);
    void    (*sda)(int release);     /* 0: drive low, 1: release (pulled high) */
    int     (*sda_in)(void);
    void    (*delay_us)(uint32_t us);
    void    (*send_report)(const uint8_t rep[64]);
} rtc_hal_t;

enum { RTC_OK = 0, RTC_NO_CHIP = 1, RTC_NOT_SET = 2, RTC_BAD = 3, RTC_VERIFY = 4 };

void rtc_init(const rtc_hal_t *hal, uint32_t now_ms);            /* first read */
int  rtc_read(rtc_time_t *t);                                     /* chip -> t; status */
int  rtc_write(const rtc_time_t *t);                              /* t -> chip, read back; status */
int  rtc_valid(const rtc_time_t *t);                              /* every field in range (day fits the month) */

/* time keeping: the last read plus the seconds since; resyncs from the chip once an hour when idle != 0 */
void rtc_poll(uint32_t now_ms, int idle);
int  rtc_now(uint32_t now_ms, rtc_time_t *t);                     /* 1 = t is a valid time */
int  rtc_handle_report(const uint8_t *rep, uint32_t len, uint32_t now_ms);   /* 1 = handled (0x26 / 0x27) */

/* calendar helpers (tests) */
uint32_t rtc_days(const rtc_time_t *t);                           /* days since 2000-01-01 */
void rtc_add_seconds(rtc_time_t *t, uint32_t s);

#define RTC_RESYNC_MS 3600000u

#endif
