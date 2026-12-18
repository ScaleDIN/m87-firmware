#ifndef LCD_STATUS_H
#define LCD_STATUS_H
/* lcd_status - draws one of the user's status pages (lcd_screen.h layouts) from live data (portable C99).
 *
 * lcd_status_begin() lays the page out (fonts picked to fit each widget's box) into a small list of drawing items;
 * lcd_status_rows() rasterises rows [y0, y1) into a 240x135 RGB565 big-endian buffer, so a frame can be spread over
 * many short calls. Integer arithmetic only (gradient dither, 4x4 supersampled edges, glyph coverage), so the
 * settings page's JavaScript copy of this renderer gives the same pixels. */
#include <stdint.h>
#include "lcd_screen.h"

#define LCD_HIST_MIN 30              /* graph: WPM per minute, the last 30 minutes */

typedef struct {
    uint8_t  time_ok;                /* 0: the clock was never set / lost its time */
    uint8_t  hour, min, sec;         /* 24-hour */
    uint8_t  wday;                   /* 0 = Sunday */
    uint8_t  day, month, year;       /* 1-based day and month, year - 2000 */
    uint8_t  leds;                   /* host LEDs: bit0 Num, bit1 Caps, bit2 Scroll */
    uint16_t wpm;                    /* words per minute over the last 60 s (5 keys = 1 word) */
    uint32_t keys_today;
    uint8_t  hist[LCD_HIST_MIN];     /* WPM per finished minute, oldest first, capped at 255 */
    /* pop-up (v0.8): a lighting change from an Fn key. pop[0] != 0: the page shows only this banner, the text in
     * capitals (A-Z 0-9 space . , - / : %), with a level bar when pop_bar != 0 (1 = empty .. 255 = full) in
     * pop_col (RGB565; 0 = the theme's accent). The settings page never sets it (screen.js has no copy of it). */
    char     pop[16];
    uint8_t  pop_bar;
    uint16_t pop_col;
    /* v0.10: connection and OS widgets */
    uint8_t  link;                   /* 0 = USB, 1-3 = Bluetooth host 1-3, 4 = switch on 2.4G (runs as USB) */
    uint8_t  link_st;                /* 0 off, 1 pairing, 2 waiting / reconnecting, 3 connected (USB: 3 configured) */
    uint8_t  blink;                  /* 0 / 1: the LINK chip blinks with it while pairing or waiting */
    uint8_t  mac;                    /* bit0 = Mac mode (Fn+Tab); bit1 = Win key locked (Fn+Left Win, Windows mode) */
    uint8_t  bat;                    /* v0.11: battery 0-100 %, 255 = no reading (BATT widget) */
    int8_t   rssi;                   /* v0.12: radio strength in dBm (-127..-1), 0 = no radio link (SIGNAL widget) */
} lcd_status_t;

void lcd_status_begin(const lcd_status_t *m, const lcd_screen_t *s, int page);
void lcd_status_rows(uint8_t *fb, int y0, int y1);
int  lcd_status_same(const lcd_status_t *a, const lcd_status_t *b);
int  lcd_sig_bars(int rssi);           /* SIGNAL: lit bars 0-4 for a strength in dBm (0 = no link) */

#endif
