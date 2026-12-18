#ifndef LCD_SCREEN_H
#define LCD_SCREEN_H
/* lcd_screen - the user's status-page layouts (v0.7 "screen builder"): up to 4 pages of widgets on a 12 x 6 grid,
 * one colour theme, 4 custom texts. Stored in the keyboard settings (kb_settings_t.screen, bytes 512-1023) and
 * edited by the settings page; drawn by lcd_status.c. Portable C99.
 *
 * Grid: column c spans x = 20c .. 20c + 20, row r spans y = 45r/2 (0, 22, 45, 67, 90, 112, 135). A widget covers
 * columns x .. x+w-1 and rows y .. y+h-1 and scales to that box. Widgets are drawn in list order (put panels first).
 *
 * Widget (8 bytes): type, x, y, w, h, opt, color, arg. color: bits 0-2 palette slot of its main colour, bits 4-6
 * font family (0 round, 1 seven-segment LCD, 2 IBM VGA pixel, 3 Jost, 4 Nixie; lcd_font.h), other bits 0.
 *   CLOCK  opt bit0 12-hour (AM / PM), bit1 seconds after the minutes;   arg: colour slot of the colon
 *   DATE   opt 0 "FRI 27 NOV", 1 "27 NOV", 2 "FRI", 3 "27.11.2026", 4 "2026-11-27"
 *   RING   seconds ring; opt bit0 the number inside
 *   LOCKS  opt bit0 Caps, bit1 Num, bit2 Scroll (shown chips; in a row if wide, stacked if tall)
 *   WPM    words per minute (last 60 s) and "WPM"
 *   KEYS   keys typed today and "KEYS"
 *   GRAPH  WPM per minute, the last 30 minutes, as bars
 *   TEXT   custom text slot `arg` (0-3); opt 0 left, 1 centre, 2 right
 *   PANEL  rounded card in its colour (a background for other widgets)
 *   LINE   divider through the middle of its box (horizontal if wide, vertical if tall)
 *   LINK   (v0.10) "USB" / "BT1".."BT3" chip, lit when connected, blinking while pairing or waiting;
 *          opt bit0 the state word beside it (ON / PAIRING / WAITING / OFF); v0.11: "2.4G" with the switch there
 *   OS     (v0.10) "WIN" / "MAC" chip (Mac mode, Fn+Tab)
 *   BATT   (v0.11) battery icon filled to the level (accent 2 at 20 % or less, empty outline without a reading);
 *          opt bit0 the percentage beside it ("72%", "--" without a reading)
 *   SIGNAL (v0.12) 4 bars rising to the right, lit up to the radio strength (-60 / -70 / -80 / -90 dBm or more),
 *          accent 2 at 1 bar or less, all dim without a radio link (USB); opt bit0 the dBm beside it ("-62", "--")
 * Palette slots: 0 background top, 1 background bottom, 2 text, 3 muted text, 4 dim, 5 accent, 6 accent 2,
 * 7 panel (cards, unlit chips, ring track). */
#include <stdint.h>

#define LCD_GRID_COLS   12
#define LCD_GRID_ROWS   6
#define LCD_SCR_PAGES   4
#define LCD_SCR_WIDGETS 12
#define LCD_SCR_TEXTS   4
#define LCD_SCR_TEXTLEN 16
#define LCD_SCR_COLORS  8

enum {
    LCD_W_NONE = 0, LCD_W_CLOCK, LCD_W_DATE, LCD_W_RING, LCD_W_LOCKS, LCD_W_WPM, LCD_W_KEYS, LCD_W_GRAPH,
    LCD_W_TEXT, LCD_W_PANEL, LCD_W_LINE, LCD_W_LINK, LCD_W_OS, LCD_W_BATT, LCD_W_SIG, LCD_W_TYPES
};
enum { LCD_C_BG_TOP, LCD_C_BG_BOT, LCD_C_TEXT, LCD_C_MUTED, LCD_C_DIM, LCD_C_ACCENT, LCD_C_ACCENT2, LCD_C_PANEL };

#define LCD_DIM_MAX 9                                  /* screen brightness steps below full (lcd_b91.c) */

typedef struct {
    uint8_t type, x, y, w, h, opt, color, arg;
} lcd_widget_t;

typedef struct {
    uint8_t      version;                              /* 512: 1 */
    uint8_t      npages;                               /* 513: 1..4 */
    uint8_t      dim;                                  /* 514: backlight, 0 = full .. LCD_DIM_MAX dimmest (v0.11) */
    uint8_t      reserved0;                            /* 515: 0 */
    uint8_t      colors[LCD_SCR_COLORS][3];            /* 516-539: RGB */
    lcd_widget_t w[LCD_SCR_PAGES][LCD_SCR_WIDGETS];    /* 540-923; unused entries all 0 */
    char         text[LCD_SCR_TEXTS][LCD_SCR_TEXTLEN]; /* 924-987: A-Z 0-9 space . , - / : %, 0-padded */
    uint8_t      reserved1[36];                        /* 988-1023: 0 */
} lcd_screen_t;

void lcd_screen_defaults(lcd_screen_t *s);
/* -1 if valid, else the byte offset (within lcd_screen_t) of the first bad field */
int  lcd_screen_check(const lcd_screen_t *s);
int  lcd_text_char_ok(char c);

#endif
