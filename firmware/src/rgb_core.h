#ifndef RGB_CORE_H
#define RGB_CORE_H
/* rgb_core - per-key RGB lighting: effects, current cap and the LED bit encoding (portable C99, host-tested).
 *
 * Hardware (HARDWARE_MAP.md "RGB lighting"): 104 WS2812-style LEDs on one data line (PB7 = PSPI MOSI, DMA),
 * 0-83 under the keys, 84-103 the edge / inside LEDs; LED power switch PC2 (high = on). Each colour bit is one
 * SPI byte, 0xC0 = 0 and 0xF0 = 1, MSB first, as stock sends them. rgb_b91.c is the hardware side.
 *
 * Current cap: the LEDs share the USB port's 500 mA with the keyboard and the battery charger. The estimate is
 * RGB_MA_PER_CH per colour channel at 255 (the LED part is unknown, so a high per-channel figure); when a frame
 * would draw more than the chosen cap, the whole frame is scaled down.
 *
 * Zones: the 20 non-key LEDs (84-103) are the left and right edge lights and a strip of 5 inside the board. Which
 * chain number sits where is a property of the board the firmware can not see, so the settings page finds it
 * once (LED finder, rgb_test) and stores it in kb_rgb_t.map; each zone then follows the keys, has its own colour
 * (solid or breathing, shared brightness and speed), or stays dark. Unplaced LEDs follow the keys. */
#include <stdint.h>
#include "kb_core.h"

#define RGB_LEDS         104
#define RGB_KEY_LEDS     84
#define RGB_BYTES        (RGB_LEDS * 24)          /* encoded frame */
#define RGB_FRAME_MS     20u                       /* 50 fps while animating */
#define RGB_REFRESH_MS   1000u                     /* a still frame is sent again this often */
#define RGB_MA_PER_CH    12u
#define RGB_EFFECTS      8                         /* 0 solid, 1 breathe, 2 rainbow wave, 3 spiral, 4 reactive,
                                                    * 5 ripple, 6 starlight, 7 custom scene */
#define RGB_FX_WAVE      2
#define RGB_FX_SPIRAL    3
#define RGB_FX_REACTIVE  4
#define RGB_FX_RIPPLE    5
#define RGB_FX_STARS     6
#define RGB_FX_CUSTOM    7

/* Scenes: up to 8 layers, drawn bottom to top; each paints the LEDs in its mask with its own effect and settings.
 * Every effect is drawn as one: the built-in settings become a scene each frame (rgb_builtin_scene), so a built-in
 * exported as a scene looks exactly the same (firmware/host/test_rgb_scene.py checks it against the old renderer).
 * Layer effects: 0-6 as above, 7 scanner (a light bouncing end to end along the layer's LEDs, with a trail that fades
 * by fade), 8 chase (a light with a 5-LED tail running round the layer's LEDs). flags: bit0 transparent: effects 4-8
 * show the layers below instead of their background; bits1-2 the order for scanner / chase: 0 the longer side (left
 * to right, or top to bottom), 1 left to right, 2 top to bottom, 3 the LED chain (the edges: up the right edge, down
 * the left); bit3 FIXED: bright as given (else bright * the RGB card's brightness / 255); bit4 FIXED_BG: the same for
 * bg_bright; bit5 RING: chase round the whole edge ring as the zones' Chase does (its tail dims before the brightness
 * curve, no background; only the layer's LEDs light up); bit6 REVERSE: that ring chase the other way round.
 * Effect 9 heatmap (v0.12): each key between the background colour (never pressed lately) and the colour (the most
 * pressed key of the layer), hue, saturation and brightness in a straight line; the keyboard counts every press (RAM,
 * from power-on), fading with a half-life set by the first heatmap layer's speed: 60, 20, 5, 1 min, 15 s.
 * Effect 10 wpm (v0.12): typing speed as a meter. Words per minute (5 key presses = 1 word) averaged over the last
 * few seconds (time constant by speed: 10, 5, 3, 2, 1 s); full scale = dist WPM (10-250). Default: a bar filling the
 * layer's LEDs in their order (bits1-2, as scanner; REVERSE from the other end), lit part the colour with its hue
 * running down by range across the full bar (green hsv 85 with range 84 ends red), the rest the background, the edge
 * LED part lit; RING: the bar grows from the middle out to both ends; GLOW (bit7, wpm only): every LED one colour,
 * background (idle) -> colour (full scale) in a straight line of hue, saturation and brightness, as heatmap.
 * phase (v0.12, protocol 18): shifts the layer's cycle by phase / 256 of a period (breathe, wave, spiral, scanner,
 * chase; no effect on reactive, ripple, stars). Stored with the presets (rgb_preset.h), edited by the settings page
 * from JSON (docs/SCENES.md). */
#define RGB_SCENES        4
#define RGB_SCENE_LAYERS  8
#define RGB_LFX_SCANNER   7
#define RGB_LFX_CHASE     8
#define RGB_LFX_HEAT      9                         /* heatmap: keys coloured by how often they were pressed lately */
#define RGB_LFX_WPM       10                        /* typing speed meter: bar, from the middle, or a colour */
#define RGB_LFX_N         11
#define RGB_LFLAG_CLEAR   0x01u
#define RGB_LFLAG_FIXED   0x08u
#define RGB_LFLAG_FIXED_BG 0x10u
#define RGB_LFLAG_RING    0x20u
#define RGB_LFLAG_REVERSE 0x40u
#define RGB_LFLAG_GLOW    0x80u                     /* wpm only: one colour by speed instead of a bar */
#define RGB_LFLAG_ALL     0x7Fu
typedef struct {
    uint8_t mask[13];                    /* LEDs 0-103, bit i = LED i */
    uint8_t effect, hue, sat, bright, speed, range, bg_hue, bg_sat, bg_bright, dist, fade, flags, phase;
} rgb_layer_t;                           /* 26 bytes (25 before protocol 18: no phase) */
typedef struct {
    char        name[15];                /* zero-padded */
    uint8_t     n;                       /* layers in use, 0-8 */
    rgb_layer_t layer[RGB_SCENE_LAYERS];
} rgb_scene_t;                           /* 224 bytes (216 before protocol 18) */
int rgb_scene_check(const rgb_scene_t *s);         /* -1 ok, else the offset of the first bad byte */
void rgb_builtin_scene(const kb_rgb_t *r, const kb_rgb2_t *r2, rgb_scene_t *s);   /* the built-in settings as a scene */
const rgb_scene_t *rgb_scene_get(int idx);         /* rgb_preset.c */
uint32_t rgb_scene_version(void);                  /* changes whenever a scene changes */
#define RGB_SPEEDS       5
#define RGB_POWER_MODES  3                         /* 0 safe ~300 mA, 1 bright ~600 mA, 2 no cap */
#define RGB_TEST_MS      10000u                    /* LED finder: one LED lit until the next command, at most this long */
#define RGB_TEST_LEVEL   64u

typedef struct {
    void (*power)(int on);                         /* LED supply switch */
    void (*send)(const uint8_t *buf, uint32_t n);  /* start sending n encoded bytes (DMA); buf stays untouched until !busy */
    int  (*busy)(void);
} rgb_port_t;

void rgb_defaults(kb_rgb_t *r);
void rgb2_defaults(kb_rgb2_t *r2, const kb_rgb_t *r);   /* r: the background starts as its colour at 1/8 */
int  rgb2_check(const kb_rgb2_t *r2);              /* -1 ok, else the offset of the first bad byte */
int  rgb_check(const kb_rgb_t *r);                 /* -1 ok, else the offset of the first bad byte */
uint32_t rgb_cap_ma(uint8_t power);                /* 0 = no cap */
/* Fn shortcuts (QMK codes 0x7820-0x782A): 1 if r changed */
int  rgb_key(kb_rgb_t *r, uint16_t code);
int  rgb_is_key(uint16_t code);
int  rgb_zone_of(const kb_rgb_t *r, int led);      /* 0 keys / not placed, 1 left edge, 2 right edge, 3 middle strip */

/* LED finder (settings page): light only LED led (0-103), white and dim, for RGB_TEST_MS or until the next call;
 * led outside 0-103 ends it. Returns the LED lit, or -1. */
int  rgb_test(int led, uint32_t ms);
/* one LED drawn over everything (also with the lighting off): the Bluetooth host key while pairing / waiting.
 * led -1 = none. c = its colour now (the caller blinks it); the frame is redrawn whenever this changes. */
void rgb_indicator(int led, const uint8_t c[3]);

/* Start-up lighting (rgb2 intro, protocol 19): played once at power-on (main.c: after USB + OTA, never in safe mode,
 * optionally not after waking from deep sleep), then faded into the normal lighting over its last part (up to
 * 0.6 s). 1-4: that scene from its start; 5 wipe: a band of the card's colour sweeps left to right, the lighting
 * behind it; 6 ripple: a ring of the colour spreads from Space, the lighting inside it; 7 rainbow: a rainbow fills
 * the board left to right, then fades into the lighting; 8 chase in: the edge ring lights up LED by LED, then the
 * keys fade in. Only while the lighting is on; drawn under the current cap like any frame.
 * rgb_intro_start: play the live settings' intro from ms for len_ms (0 = stop); rgb_intro_playing: 1 while it runs.
 * rgb_frame: the frame the task would send now (the intro, or the lighting), before the cap. */
#define RGB_INTRO_N       9                         /* intro values 0-8 */
#define RGB_INTRO_SCENE1  1
#define RGB_INTRO_WIPE    5
#define RGB_INTRO_RIPPLE  6
#define RGB_INTRO_RAINBOW 7
#define RGB_INTRO_CHASE   8
#define RGB_INTRO_NO_WAKE 0x01u                     /* intro_flags bit0 */
#define RGB_INTRO_DEFAULT_MS 3000u                  /* intro_len 0 and no screen boot animation */
void rgb_intro_start(uint32_t ms, uint32_t len_ms);
int  rgb_intro_playing(void);
void rgb_frame(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms, uint8_t px[RGB_LEDS][3]);

/* a key went down (key index row * 15 + col): reactive, ripple, heatmap, wpm */
void rgb_press(int key, uint32_t ms);

/* building blocks, exposed for the host tests */
void rgb_hsv(uint8_t h, uint8_t s, uint8_t v, uint8_t out[3]);
void rgb_render(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms, uint8_t px[RGB_LEDS][3]);
uint32_t rgb_cap(uint8_t px[RGB_LEDS][3], uint8_t power);          /* scales px down; returns the estimate in mA */
void rgb_encode(const uint8_t px[RGB_LEDS][3], uint8_t out[RGB_BYTES]);

/* the task: renders / sends when needed; call it every main-loop pass */
void rgb_init(const rgb_port_t *port);
void rgb_task(uint32_t ms, const kb_rgb_t *r, const kb_rgb2_t *r2);
uint32_t rgb_last_ma(void);                        /* estimate of the last frame sent */
uint32_t rgb_frames(void);

#endif
