/* lcd_screen.c - default layout and validation of the screen-builder data (lcd_screen.h). */
#include <stddef.h>
#include <string.h>
#include "lcd_screen.h"
#include "lcd_font.h"       /* LCD_FAMILIES */

typedef char screen_size_check[(sizeof(lcd_screen_t) == 512) ? 1 : -1];

/* the status page (0.12.3: the top row of the author's own keyboard, read back 2026-12-18): connection, WIN / MAC,
 * signal, battery on top, clock + seconds ring, date + keys, lock chips + WPM; theme "Midnight" (teal / pink) */
static const lcd_widget_t default_page[] = {
    {LCD_W_LINK, 0, 0, 3, 1, 1, LCD_C_ACCENT, 0},
    {LCD_W_BATT, 9, 0, 3, 1, 1, LCD_C_ACCENT, 0},
    {LCD_W_CLOCK, 0, 1, 9, 3, 0, LCD_C_TEXT, LCD_C_ACCENT},
    {LCD_W_RING, 9, 1, 3, 3, 1, LCD_C_ACCENT, 0},
    {LCD_W_DATE, 0, 4, 6, 1, 0, LCD_C_MUTED, 0},
    {LCD_W_KEYS, 6, 4, 6, 1, 0, LCD_C_MUTED, 0},
    {LCD_W_LOCKS, 0, 5, 7, 1, 7, LCD_C_ACCENT, 0},
    {LCD_W_WPM, 7, 5, 5, 1, 0, LCD_C_ACCENT2, 0},
    {LCD_W_OS, 3, 0, 3, 1, 0, LCD_C_ACCENT2, 0},
    {LCD_W_SIG, 6, 0, 3, 1, 1, LCD_C_ACCENT, 0},
};
static const uint8_t default_colors[LCD_SCR_COLORS][3] = {
    {0x0A, 0x0F, 0x1E}, {0x1C, 0x18, 0x38}, {0xF1, 0xF4, 0xFF}, {0x8C, 0x94, 0xBA},
    {0x4C, 0x55, 0x7C}, {0x5E, 0xEA, 0xD4}, {0xF5, 0xA3, 0xC7}, {0x1D, 0x23, 0x42},
};

void lcd_screen_defaults(lcd_screen_t *s)
{
    memset(s, 0, sizeof *s);
    s->version = 1;
    s->npages = 1;
    memcpy(s->colors, default_colors, sizeof default_colors);
    memcpy(s->w[0], default_page, sizeof default_page);
}

int lcd_text_char_ok(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == ',' || c == '-' ||
           c == '/' || c == ':' || c == '%';
}

int lcd_screen_check(const lcd_screen_t *s)
{
    if (s->version != 1) return (int)offsetof(lcd_screen_t, version);
    if (s->npages < 1 || s->npages > LCD_SCR_PAGES) return (int)offsetof(lcd_screen_t, npages);
    if (s->dim > LCD_DIM_MAX) return (int)offsetof(lcd_screen_t, dim);
    if (s->reserved0) return (int)offsetof(lcd_screen_t, reserved0);
    for (int p = 0; p < LCD_SCR_PAGES; p++) {
        for (int i = 0; i < LCD_SCR_WIDGETS; i++) {
            const lcd_widget_t *w = &s->w[p][i];
            int off = (int)offsetof(lcd_screen_t, w) + (p * LCD_SCR_WIDGETS + i) * (int)sizeof *w;
            static const uint8_t zero[sizeof(lcd_widget_t)];
            if (w->type == LCD_W_NONE) {
                if (memcmp(w, zero, sizeof *w)) return off;
                continue;
            }
            if (w->type >= LCD_W_TYPES) return off;
            if (w->w < 1 || w->h < 1 || w->x + w->w > LCD_GRID_COLS || w->y + w->h > LCD_GRID_ROWS) return off + 1;
            if ((w->color & 0x88u) || ((w->color >> 4) & 7) >= LCD_FAMILIES) return off + 6;   /* bits 0-2 slot, 4-6 font */
            switch (w->type) {
            case LCD_W_CLOCK:
                if (w->opt & ~3u) return off + 5;
                if (w->arg >= LCD_SCR_COLORS) return off + 7;
                break;
            case LCD_W_DATE:
                if (w->opt > 4) return off + 5;
                if (w->arg) return off + 7;
                break;
            case LCD_W_RING:
                if (w->opt & ~1u) return off + 5;
                if (w->arg) return off + 7;
                break;
            case LCD_W_LOCKS:
                if (w->opt & ~7u || !w->opt) return off + 5;
                if (w->arg) return off + 7;
                break;
            case LCD_W_LINK:
            case LCD_W_BATT:
            case LCD_W_SIG:
                if (w->opt & ~1u) return off + 5;
                if (w->arg) return off + 7;
                break;
            case LCD_W_TEXT:
                if (w->opt > 2) return off + 5;
                if (w->arg >= LCD_SCR_TEXTS) return off + 7;
                break;
            default:
                if (w->opt) return off + 5;
                if (w->arg) return off + 7;
                break;
            }
        }
    }
    for (int t = 0; t < LCD_SCR_TEXTS; t++) {
        int ended = 0;
        for (int i = 0; i < LCD_SCR_TEXTLEN; i++) {
            char c = s->text[t][i];
            int off = (int)offsetof(lcd_screen_t, text) + t * LCD_SCR_TEXTLEN + i;
            if (!c) ended = 1;
            else if (ended || !lcd_text_char_ok(c)) return off;
        }
    }
    for (unsigned i = 0; i < sizeof s->reserved1; i++) {
        if (s->reserved1[i]) return (int)offsetof(lcd_screen_t, reserved1) + (int)i;
    }
    return -1;
}
