#ifndef KB_CORE_H
#define KB_CORE_H
/* kb_core - portable keyboard logic for the M87 (no chip code; host-tested in firmware/host/).
 *
 * Input:  one raw matrix scan per millisecond (kb_core_scan) and encoder samples (kb_core_encoder).
 * Output: queued 8-byte boot-keyboard reports, 22-byte NKRO reports (the same key states as a bitmap, so any
 *         number of held keys reaches the host; main.c sends one of the two kinds) and 16-bit consumer usages.
 *
 * Key index = row*15 + col (stock layout, HARDWARE_MAP.md):
 *   rows 0-5  real matrix rows, row 6 = PC4 read with column 14 (index 104, dead slot),
 *   row 7     virtual encoder keys: R7C0 (index 105) = one direction, R7C1 (index 106) = the other.
 * Keycodes are the stock QMK/VIA codes (re/keymap.json): 0x04-0xA4 HID keyboard usages,
 * 0xE0-0xE7 modifiers, 0xA8-0xB5 QMK media codes, 0x5F10 (VIA FN_MO13) = momentary Fn layer.
 * Stock function codes (re/fn_combos.md) are accepted in the keymap: 0x7820-0x782A lighting,
 * 0x7F00-0x7F0D vendor (LCD page, Mac/Win, ...), 0x7C00 = hold 3 s to reset the settings (kb_cfg).
 * 0x7F07 / 0x7F08 (Fn+End / Fn+Home) step the LCD page, 0x7F09 (Fn+Tab) toggles Mac mode, 0x7F0C / 0x7F0D (Fn+knob)
 * screen brightness up / down (main.c). */
#include <stdint.h>
#include "lcd_screen.h"

#define KB_COLS        15
#define KB_ROWS        8
#define KB_KEYS        (KB_ROWS * KB_COLS)
#define KB_LAYERS      2
#define KB_IDX(r, c)   ((r) * KB_COLS + (c))
#define KB_IDX_ESC     KB_IDX(0, 0)
#define KB_IDX_PC4     KB_IDX(6, 14)
#define KB_IDX_ENC_NEG KB_IDX(7, 0)      /* stock: 0xAA Vol- */
#define KB_IDX_ENC_POS KB_IDX(7, 1)      /* stock: 0xA9 Vol+ */

/* Debounce (v0.6.2, "eager on press"): a press is sent after KB_PRESS_SCANS closed scans (1 = the first scan that
 * sees it, ~1 ms), then that key's input is ignored for KB_DEBOUNCE_SCANS scans so contact bounce can't make a
 * second press; a release needs KB_DEBOUNCE_SCANS open scans in a row (5 ms), as before. */
#define KB_PRESS_SCANS    1
#define KB_DEBOUNCE_SCANS 5

#define KB_CODE_FN     0x5F10u
#define KB_CODE_MO1    0x5101u           /* QMK MO(1): treated like Fn */
#define KB_CODE_RESET  0x7C00u           /* stock QK_BOOT: hold 3 s = settings back to defaults */

#define KB_KNOB_MAX    8                 /* HID presses per knob click */
#define KB_QUEUE_LEN   32
#define KB_NKRO_LEN    22                /* [modifier bits][21 bytes: bit u = HID usage u, 0x00..0xA7] */
#define KB_NKRO_USAGES 168

/* RGB lighting (v0.8, settings bytes 487-511; rgb_core.h). ver 0 = a record from before v0.8 (zeros here):
 * kb_cfg fills in rgb_defaults() on load and on APPLY. */
typedef struct {
    uint8_t ver;                          /* 487: 1 */
    uint8_t flags;                        /* 488: bit0 = on */
    uint8_t effect;                       /* 489: 0 solid, 1 breathe, 2 wave, 3 spiral, 4 reactive, 5 ripple, 6 starlight,
                                           *  7 custom scene (rgb2.scene) */
    uint8_t hue, sat;                     /* 490, 491: colour, 0-255 each (sat 0 = white) */
    uint8_t bright;                       /* 492: 0-255 */
    uint8_t speed;                        /* 493: 0 slow .. 4 fast */
    uint8_t power;                        /* 494: current cap, 0 safe ~300 mA, 1 ~600 mA, 2 none */
    struct {
        uint8_t mode;                     /* 0 follow the keys, 1 own colour, 2 own colour breathing, 3 off,
                                           *  4 chase (a light running round the edge ring, in the zone colour) */
        uint8_t hue, sat;
    } zone[3];                            /* 495-503: left edge, right edge, middle strip */
    uint8_t map[5];                       /* 504-508: zone of LEDs 84-103, 2 bits each (LED 84 + k: byte k / 4,
                                           *  bits 2 * (k % 4)); 0 = not placed (follows the keys), 1-3 = zone */
    uint8_t wb_cut[3];                    /* 509-511: colour balance, taken off red / green / blue (0 = none, 255 =
                                           *  that channel off); the LEDs' white is bluish */
} kb_rgb_t;                               /* zeros in 495-511 = every LED follows the keys, no colour balance */
#define RGB_FLAG_ON 0x01u
#define RGB_ZONES 3
#define RGB_ZONE_FOLLOW 0u
#define RGB_ZONE_OWN 1u
#define RGB_ZONE_BREATHE 2u
#define RGB_ZONE_OFF 3u
#define RGB_ZONE_CHASE 4u
#define RGB_ZONE_MODES 5u

/* RGB lighting, second block (v0.8, settings bytes 1024-1087, record version 3). ver 0 = a record from before it:
 * kb_cfg fills in rgb2_defaults() (taken from the first block, so the look stays as it was). */
typedef struct {
    uint8_t ver;                          /* 1024: 1 */
    uint8_t range;                        /* 1025: colour range of wave / spiral / stars: 255 = the whole colour wheel
                                           *  (stars: any colour), smaller = a band around the hue, 0 = the hue only */
    uint8_t bg_hue, bg_sat, bg_bright;    /* 1026-1028: reactive / ripple / stars background (bright 0 = dark) */
    uint8_t dist;                         /* 1029: ripple: how far a ring spreads, quarter keys (8-255) */
    uint8_t fade;                         /* 1030: reactive / ripple / stars: how long a flash fades, 150 + 12 x fade ms */
    uint8_t scene;                        /* 1031: the custom scene effect 7 plays (0-3, rgb_preset.h) */
    struct {                              /* 1032-1040 (protocol 16): per zone (left edge, right edge, middle strip) */
        uint8_t bright;                   /*  brightness, 0 = the keys' (rgb.bright), 1-255 its own */
        uint8_t speed;                    /*  Breathe / Chase speed, 0 = the keys' (rgb.speed), 1-5 = speed 0-4 */
        uint8_t flags;                    /*  bit0 = Chase runs the other way round */
    } zx[3];
    uint8_t intro;                        /* 1041 (protocol 19): start-up lighting, 0 off, 1-4 scene 1-4,
                                           *  5 wipe, 6 ripple from Space, 7 rainbow fill, 8 edges chase in */
    uint8_t intro_len;                    /* 1042: 0 = as long as the screen's boot animation (3 s without one),
                                           *  5-100 = 0.5-10 s */
    uint8_t intro_flags;                  /* 1043: bit0 = not after waking from deep sleep */
    uint8_t reserved[44];                 /* 1044-1087: 0 */
} kb_rgb2_t;
#define RGB_ZX_REVERSE 0x01u

/* Everything the user can change. Stored as-is (little-endian) by kb_cfg; 1088 bytes (1024 before the second RGB
 * block, 512 before v0.7). */
typedef struct {
    uint16_t keymap[KB_LAYERS][KB_KEYS];  /* layer 0 = base, 1 = Fn; 0 = nothing (Fn layer: use base) */
    uint8_t  knob_presses;                /* presses sent per click, 1..KB_KNOB_MAX */
    uint8_t  knob_reverse;                /* 1 = swap the two directions */
    uint8_t  lcd_page;                    /* 482: 0-3 status page 1-4, 4 animation 1, 5 animation 2 (v0.7;
                                           *      v0.5-v0.6 records: 1 / 2 = the animations, migrated on load) */
    uint8_t  lcd_flags;                   /* 483: bit0 = no boot animation */
    uint16_t lcd_delay_ms;                /* 484: animation frame delay, 0 = stock's, else 10..2000 */
    uint8_t  kb_flags;                    /* 486: bit0 = 6-key rollover only (NKRO off); 0 = NKRO (v0.6); bit1 = Mac mode; bit2 = Win key lock (v0.12, proto 20) */
    kb_rgb_t rgb;                         /* 487-511: RGB lighting (v0.8; zeros in older records, see kb_rgb_t) */
    lcd_screen_t screen;                  /* 512-1023: status-page layouts and theme (v0.7, lcd_screen.h) */
    kb_rgb2_t rgb2;                       /* 1024-1087: RGB lighting, second block (v0.8) */
} kb_settings_t;

extern const uint16_t kb_default_keymap[KB_LAYERS][KB_KEYS];   /* keymap.c (generated) */

void kb_settings_defaults(kb_settings_t *s);
int  kb_code_known(uint16_t code);
#define KB_LCD_NO_BOOT_ANIM 0x01u
#define KB_LCD_PAGE_ANIM1   4u
#define KB_LCD_PAGE_ANIM2   5u
#define KB_FLAG_6KRO        0x01u
#define KB_FLAG_MAC         0x02u    /* Mac mode (v0.10): Alt and GUI swapped, so they act as Option and Cmd */
#define KB_FLAG_WINLOCK     0x04u    /* Win key lock (proto 20, Fn+Left Win as stock): no GUI in Windows mode */
#define KB_FLAGS_ALL        (KB_FLAG_6KRO | KB_FLAG_MAC | KB_FLAG_WINLOCK)

/* -1 if valid, else the first bad field: 0..239 keymap entry (layer*120 + idx), 240 knob_presses,
 * 241 knob_reverse, 242 (reserved bytes, before v0.8), 243 lcd_page, 244 lcd_flags, 245 lcd_delay_ms, 246 kb_flags,
 * 247 + n: byte n of rgb (rgb_check),
 * 512 + n: byte n of the screen block (lcd_screen_check), 1024 + n: byte n of rgb2 (rgb2_check). */
int  kb_settings_check(const kb_settings_t *s);
void kb_settings_fixup(kb_settings_t *s);   /* records from before v0.8: RGB defaults */

/* s is read live (not copied): kb_cfg may change it between calls. */
void kb_core_init(const kb_settings_t *s);

/* One full scan. cols[c] bit r (r = 0..6) = 1 when key (r, c) reads closed. Call every ~1 ms. */
void kb_core_scan(const uint8_t cols[KB_COLS]);

/* Encoder pins as (!A) | (!B) << 1, i.e. bit set = pin low (stock @ 0x20014584). Call often. */
void kb_core_encoder(uint8_t state);

/* Pop the next report to send. Return 1 if one was pending. */
int kb_core_pop_keyboard(uint8_t rep[8]);
int kb_core_pop_nkro(uint8_t rep[KB_NKRO_LEN]);
/* The newest state of each kind (what the host should end up with), e.g. when switching between them. */
void kb_core_current_keyboard(uint8_t rep[8]);
void kb_core_current_nkro(uint8_t rep[KB_NKRO_LEN]);
int kb_core_pop_consumer(uint16_t *usage);
void kb_core_flush(void);                 /* drop queued reports (host not listening) */
/* Vendor-code key presses (0x7F00-0x7F0D: LCD page, Mac/Win, ...; 0x7820-0x782A: RGB), handled on the keyboard itself.
 * Not dropped by kb_core_flush. */
int kb_core_pop_vendor(uint16_t *code);
/* Key indices of the latest key presses (any key, for the lighting); 1 if one was popped. */
int kb_core_pop_press(int *idx);

/* Debounced state and diagnostics (tests). */
int kb_core_key_down(int idx);
int kb_core_fn_active(void);
int kb_core_code_held(uint16_t code);     /* a held key was pressed with this code */
void kb_core_keys(uint8_t bitmap[15]);    /* debounced keys, bit idx (rows 0..6) */
int kb_core_idle(void);                   /* no key held */
uint32_t kb_core_presses(void);           /* key presses that typed something (0x04-0xA4) since init */

/* QMK media keycode -> HID consumer usage (0 if not a media code). */
uint16_t kb_consumer_usage(uint16_t code);

/* Esc safe-mode decision from n boot-time samples (1 = Esc closed): held = at most one miss. */
int kb_safe_mode_decide(const uint8_t *samples, int n);

#endif
