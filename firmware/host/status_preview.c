/* Host side of the status-page renderer (status_sim.dll): lcd_status.c + lcd_screen.c with a model passed as plain
 * numbers, used by preview_status.py (PNG previews) and test_lcd.py / test_screen.py. */
#include <stdint.h>
#include <string.h>
#include "../src/lcd_core.h"
#include "../src/lcd_screen.h"
#include "../src/lcd_status.h"
#include "fontpack_host.h"

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

EXPORT int status_font_load(const uint8_t *bin, uint32_t len) { return fp_load(bin, len, 1); }

EXPORT void status_default_screen(uint8_t out[512])
{
    lcd_screen_t s;
    lcd_screen_defaults(&s);
    memcpy(out, &s, sizeof s);
}

EXPORT int status_check_screen(const uint8_t in[512])
{
    lcd_screen_t s;
    memcpy(&s, in, sizeof s);
    return lcd_screen_check(&s);
}

/* v: time_ok hour min sec wday day month year leds wpm keys_today link link_st blink mac bat rssi (low byte, signed);
 * hist: 30 bytes */
EXPORT void status_render(const uint32_t v[17], const uint8_t hist[30], const uint8_t screen[512], int page, int band,
                          uint8_t *fb)
{
    lcd_status_t m;
    lcd_screen_t s;
    memset(&m, 0, sizeof m);
    m.time_ok = (uint8_t)v[0]; m.hour = (uint8_t)v[1]; m.min = (uint8_t)v[2]; m.sec = (uint8_t)v[3];
    m.wday = (uint8_t)v[4]; m.day = (uint8_t)v[5]; m.month = (uint8_t)v[6]; m.year = (uint8_t)v[7];
    m.leds = (uint8_t)v[8]; m.wpm = (uint16_t)v[9]; m.keys_today = v[10];
    m.link = (uint8_t)v[11]; m.link_st = (uint8_t)v[12]; m.blink = (uint8_t)v[13]; m.mac = (uint8_t)v[14]; m.bat = (uint8_t)v[15];
    m.rssi = (int8_t)(uint8_t)v[16];
    memcpy(m.hist, hist, sizeof m.hist);
    memcpy(&s, screen, sizeof s);
    lcd_status_begin(&m, &s, page);
    if (band < 1) band = 1;
    for (int y = 0; y < LCD_H; y += band) lcd_status_rows(fb, y, y + band);
}
