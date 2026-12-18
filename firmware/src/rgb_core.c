/* rgb_core.c - see rgb_core.h */
#include <string.h>
#include "rgb_core.h"
#include "rgb_layout.h"

/* On the keyboard the per-frame code sits in RAM (.ram_code), so a frame doesn't wait on flash fetches (the screen's
 * font reads keep evicting the cache). RGB_FAST: a function of its own in RAM; RGB_RAM: in RAM, may be inlined. */
#ifdef MCU_CORE_B91
#define RGB_FAST __attribute__((section(".ram_code"), noinline))
#define RGB_RAM  __attribute__((section(".ram_code")))
#else
#define RGB_FAST
#define RGB_RAM
#endif

static const uint16_t breathe_ms[RGB_SPEEDS] = {6000, 4500, 3000, 2000, 1200};   /* speed 0 slow .. 4 fast */
static const uint16_t cap_ma[RGB_POWER_MODES] = {300, 600, 0};

void rgb_defaults(kb_rgb_t *r)
{
    memset(r, 0, sizeof *r);
    r->ver = 1;
    r->flags = RGB_FLAG_ON;  /* on out of the box (0.12.3; before: off until Fn+Bksp or the page) */
    r->effect = RGB_FX_WAVE; /* a rainbow: the wave over the whole colour wheel (rgb2 range 255) */
    r->hue = 0;
    r->sat = 255;
    r->bright = 128;
    r->speed = 2;
    r->power = 0;          /* safe */
    /* LED places of the M87 (found with the settings page's LED finder, 2026-11-27): 84-88 the middle strip left to
     * right, 89-95 the right edge bottom to top, 96-102 the left edge top to bottom, 103 not visible */
    for (int k = 0; k < RGB_LEDS - RGB_KEY_LEDS; k++) {
        int z = k < 5 ? 3 : k < 12 ? 2 : k < 19 ? 1 : 0;
        r->map[k >> 2] |= (uint8_t)(z << ((k & 3) * 2));
    }
}

int rgb_check(const kb_rgb_t *r)
{
    if (r->ver != 1) return 0;
    if (r->flags & ~RGB_FLAG_ON) return 1;
    if (r->effect >= RGB_EFFECTS) return 2;
    if (r->speed >= RGB_SPEEDS) return 6;
    if (r->power >= RGB_POWER_MODES) return 7;
    for (int z = 0; z < RGB_ZONES; z++) {
        if (r->zone[z].mode >= RGB_ZONE_MODES) return 8 + 3 * z;
    }
    return -1;
}

uint32_t rgb_cap_ma(uint8_t power)
{
    return power < RGB_POWER_MODES ? cap_ma[power] : cap_ma[0];
}

int rgb_is_key(uint16_t code)
{
    return code >= 0x7820 && code <= 0x782A;
}

static uint8_t step(uint8_t v, int d)
{
    int n = (int)v + d;
    return (uint8_t)(n < 0 ? 0 : n > 255 ? 255 : n);
}

int rgb_key(kb_rgb_t *r, uint16_t code)
{
    kb_rgb_t old = *r;
    switch (code) {
    case 0x7820: r->flags ^= RGB_FLAG_ON; break;                                          /* RGB_TOG */
    case 0x7821: r->effect = (uint8_t)((r->effect + 1) % RGB_EFFECTS); r->flags |= RGB_FLAG_ON; break;   /* MOD */
    case 0x7822: r->effect = (uint8_t)((r->effect + RGB_EFFECTS - 1) % RGB_EFFECTS); r->flags |= RGB_FLAG_ON; break;
    case 0x7823: r->hue = (uint8_t)(r->hue + 16); break;                                  /* HUI / HUD wrap round */
    case 0x7824: r->hue = (uint8_t)(r->hue - 16); break;
    case 0x7825: r->sat = step(r->sat, 32); break;                                        /* SAI / SAD */
    case 0x7826: r->sat = step(r->sat, -32); break;
    case 0x7827: r->bright = step(r->bright, 32); break;                                  /* VAI / VAD */
    case 0x7828: r->bright = step(r->bright, -32); break;
    case 0x7829: if (r->speed + 1 < RGB_SPEEDS) r->speed++; break;                        /* SPI / SPD */
    case 0x782A: if (r->speed) r->speed--; break;
    default: break;
    }
    return memcmp(&old, r, sizeof old) != 0;
}

/* hue 0-255 round the colour wheel (0 red, 85 green, 170 blue) */
RGB_FAST void rgb_hsv(uint8_t h, uint8_t s, uint8_t v, uint8_t out[3])
{
    uint32_t region = h * 6u / 256u, rem = h * 6u - region * 256u;         /* rem 0..255 within the sixth */
    uint8_t p = (uint8_t)(v * (255u - s) / 255u);
    uint8_t q = (uint8_t)(v * (255u - s * rem / 255u) / 255u);
    uint8_t t = (uint8_t)(v * (255u - s * (255u - rem) / 255u) / 255u);
    uint8_t r, g, b;
    switch (region) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    out[0] = r; out[1] = g; out[2] = b;
}

/* brightness 0-255 to LED level: squared, so the steps look even (the eye is far more sensitive at the low end) */
static RGB_RAM uint8_t level(uint32_t b)
{
    uint32_t v = b * b / 255u;
    return (uint8_t)(b && !v ? 1 : v);
}

/* ---------------------------------------------------------------- effects
 * 0 solid, 1 breathe: one colour. 2 rainbow wave (left to right), 3 spiral (round the centre): colours from the wheel
 * laid over the board; range 255 = the whole wheel turning, smaller = a band of that width centred on the hue, swaying.
 * 4 reactive: a pressed key flashes the colour and fades. 5 ripple: a ring of the colour spreads out from each
 * pressed key, up to dist. 6 starlight: random LEDs flare up and fade; each star's colour is the hue give or take
 * range / 2. 4-6 over the background colour (rgb2 bg_*); fade sets how long a flash takes to fade. Speed: how fast
 * the wheel turns (2, 3), a ring travels (5), stars appear (6), a breath (1) or the chase (zones). Zones that follow
 * the keys take part by their position. */
static const uint16_t wave_ms[RGB_SPEEDS] = {9000, 6000, 4000, 2600, 1600};    /* one turn of the colour wheel */
static const uint8_t ripple_v[RGB_SPEEDS] = {18, 26, 36, 50, 70};               /* quarter keys per second */
static const uint8_t stars_ps[RGB_SPEEDS] = {3, 5, 8, 12, 18};                  /* new stars per second */
static const uint16_t chase_ms[RGB_SPEEDS] = {6000, 4500, 3000, 2000, 1300};    /* once round the edge ring */
#define RIPPLES      6
#define RIPPLE_W     7                    /* ring width, quarter keys */
#define FADE_MS(f)   (150u + 12u * (f))

static uint16_t heat[RGB_LEDS];           /* 0-65535: star / scanner glow */
static uint16_t kheat[RGB_LEDS];          /* 0-65535: pressed-key glow (reactive, ripple) */
static uint8_t star_hue[RGB_LEDS];
static struct { uint8_t x, y, on; uint32_t t; } rip[RIPPLES];
static uint8_t rip_next;
static uint32_t fx_ms, rnd = 0x9E3779B9u;

void rgb2_defaults(kb_rgb2_t *r2, const kb_rgb_t *r)
{
    memset(r2, 0, sizeof *r2);
    r2->ver = 1;
    r2->range = 255;                      /* the whole colour wheel, as before the second block */
    r2->bg_hue = r ? r->hue : 0;          /* background: the key colour at 1/8, as before */
    r2->bg_sat = r ? r->sat : 0;
    r2->bg_bright = (uint8_t)((r ? r->bright : 128) / 8u);
    r2->dist = 100;
    r2->fade = 71;                        /* about 1 s */
}

int rgb2_check(const kb_rgb2_t *r2)
{
    if (r2->ver != 1) return 0;
    if (r2->dist < 8) return 5;
    if (r2->scene >= RGB_SCENES) return 7;
    for (int z = 0; z < RGB_ZONES; z++) {
        if (r2->zx[z].speed > RGB_SPEEDS) return 8 + 3 * z + 1;
        if (r2->zx[z].flags & ~RGB_ZX_REVERSE) return 8 + 3 * z + 2;
    }
    if (r2->intro >= RGB_INTRO_N) return 17;
    if (r2->intro_len && (r2->intro_len < 5 || r2->intro_len > 100)) return 18;
    if (r2->intro_flags & ~RGB_INTRO_NO_WAKE) return 19;
    for (unsigned i = 0; i < sizeof r2->reserved; i++) {
        if (r2->reserved[i]) return 20 + (int)i;
    }
    return -1;
}

static RGB_RAM uint32_t rand32(void)              /* xorshift32 */
{
    rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
    return rnd;
}

/* heatmap (layer effect 9): how often each key was pressed lately, in 1/65536 presses, halving every half-life */
static uint32_t press_cnt[RGB_KEY_LEDS], heat_ms;
static uint8_t heat_sp = 2, heat_have;
static const uint32_t heat_k24[RGB_SPEEDS] = {323, 969, 3876, 19371, 77348};   /* per 100 ms: (1 - 2^(-0.1 s / half-life)) * 2^24 */

static void heat_tick(uint32_t ms)                       /* the counts fade with the time gone by (also while dark) */
{
    uint32_t n, m, f = 1u << 24;
    if (!heat_have) { heat_have = 1; heat_ms = ms; return; }
    n = (ms - heat_ms) / 100u;
    if (!n) return;
    heat_ms += n * 100u;
    m = (1u << 24) - heat_k24[heat_sp < RGB_SPEEDS ? heat_sp : 2];
    while (n) {                                           /* f = m^n, 8.24 fixed point */
        if (n & 1u) f = (uint32_t)((uint64_t)f * m >> 24);
        m = (uint32_t)((uint64_t)m * m >> 24);
        n >>= 1;
    }
    for (int i = 0; i < RGB_KEY_LEDS; i++) press_cnt[i] = (uint32_t)((uint64_t)press_cnt[i] * f >> 24);
}

/* wpm (layer effect 10): key presses in a leaky bucket per speed, 1/65536 presses, draining with time constant tau;
 * at a steady rate the bucket holds rate * tau presses, so WPM = 12 * presses / tau (s). Updated in 10 ms steps. */
static uint32_t wpm_acc[RGB_SPEEDS], wpm_ms;
static uint8_t wpm_have;
static const uint16_t wpm_tau[RGB_SPEEDS] = {10000, 5000, 3000, 2000, 1000};           /* ms */
static const uint32_t wpm_k24[RGB_SPEEDS] = {16769, 33521, 55831, 83677, 166936};      /* per 10 ms: (1 - e^(-10 ms / tau)) * 2^24 */

static void wpm_tick(uint32_t ms)
{
    uint32_t n;
    if (!wpm_have) { wpm_have = 1; wpm_ms = ms; return; }
    n = (ms - wpm_ms) / 10u;
    if (!n) return;
    wpm_ms += n * 10u;
    for (int s = 0; s < RGB_SPEEDS; s++) {
        uint32_t m = (1u << 24) - wpm_k24[s], f = 1u << 24, k = n;
        if (n > 6000u) { wpm_acc[s] = 0; continue; }       /* a minute and more: under 0.3 % left, call it empty */
        while (k) {
            if (k & 1u) f = (uint32_t)((uint64_t)f * m >> 24);
            m = (uint32_t)((uint64_t)m * m >> 24);
            k >>= 1;
        }
        wpm_acc[s] = (uint32_t)((uint64_t)wpm_acc[s] * f >> 24);
    }
}

/* how full the meter is, 0-65535: WPM at speed sp / full-scale WPM */
static RGB_RAM uint32_t wpm_fill(int sp, uint32_t full)
{
    const uint64_t f = (uint64_t)wpm_acc[sp] * 12000u * 65535u / (65536ull * wpm_tau[sp] * (full ? full : 1u));
    return f > 65535u ? 65535u : (uint32_t)f;
}

void rgb_press(int key, uint32_t ms)
{
    uint8_t led;
    wpm_tick(ms);                                         /* every key counts, with a light or not */
    for (int s = 0; s < RGB_SPEEDS; s++) if (wpm_acc[s] < 0xFF000000u) wpm_acc[s] += 65536u;
    if (key < 0 || key >= RGB_KEY_IDX || (led = rgb_led_of_key[key]) == 0xFF) return;
    kheat[led] = 65535u;
    heat_tick(ms);                                        /* the time before this press fades first */
    if (led < RGB_KEY_LEDS && press_cnt[led] < 0xFF000000u) press_cnt[led] += 65536u;
    rip[rip_next].x = rgb_x[led];
    rip[rip_next].y = rgb_y[led];
    rip[rip_next].t = ms;
    rip[rip_next].on = 1;
    rip_next = (uint8_t)((rip_next + 1) % RIPPLES);
}

/* brightness after the breathing curve: effect 1 only */
static RGB_RAM uint32_t breath_of(uint32_t bright, int speed, uint32_t ms)
{
    uint32_t per = breathe_ms[speed >= 0 && speed < RGB_SPEEDS ? speed : 2], ph = ms % per, half = per / 2;
    uint32_t t = (ph < half ? ph : per - ph) * 256u / half;          /* 0..256 */
    uint32_t s = t * t * (768u - 2u * t) / 65536u;                   /* smoothstep, 0..256 */
    return bright * (s > 255 ? 255 : s) / 255u;
}

static RGB_RAM uint32_t breath(const kb_rgb_t *r, uint32_t ms)
{
    return breath_of(r->bright, r->speed, ms);
}

/* one colour at the shared brightness: effect 0 solid, 1 breathe */
static RGB_RAM void colour(int effect, uint8_t hue, uint8_t sat, const kb_rgb_t *r, uint32_t ms, uint8_t c[3])
{
    rgb_hsv(hue, sat, level(effect == 1 ? breath(r, ms) : r->bright), c);
}

RGB_RAM int rgb_zone_of(const kb_rgb_t *r, int led)
{
    int k = led - RGB_KEY_LEDS;
    if (k < 0 || k >= RGB_LEDS - RGB_KEY_LEDS) return 0;
    return (r->map[k >> 2] >> ((k & 3) * 2)) & 3;
}

static RGB_RAM uint32_t isqrt_dist(int dx, int dy)  /* about sqrt(dx^2 + dy^2), octagon */
{
    uint32_t a = (uint32_t)(dx < 0 ? -dx : dx), b = (uint32_t)(dy < 0 ? -dy : dy);
    return a > b ? a + b / 2 - b / 8 : b + a / 2 - a / 8;
}

/* a hue from the range around r->hue: t 0-255 across it; range 255 = the whole wheel (t straight on) */
static RGB_RAM uint8_t ranged(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t t, int sway)
{
    uint32_t w = r2->range;
    if (w >= 255) return (uint8_t)(r->hue + t);
    if (sway) t = (t & 255u) < 128u ? (t & 127u) * 2u : (255u - (t & 255u)) * 2u;   /* there and back: no jump */
    return (uint8_t)(r->hue - w / 2u + (t & 255u) * w / 255u);
}

/* 0-65535: how much of the colour (over the background) LED i shows in effects 4-6 */
static RGB_FAST uint32_t fx_amount(const kb_rgb_t *r, const kb_rgb2_t *r2, int i, uint32_t ms)
{
    uint32_t a = r->effect == RGB_FX_STARS || r->effect >= RGB_LFX_SCANNER ? heat[i] : kheat[i];
    if (r->effect == RGB_FX_RIPPLE) {
        const int sp = r->speed < RGB_SPEEDS ? r->speed : 2;
        const uint32_t end = r2->dist;
        for (int k = 0; k < RIPPLES; k++) {
            uint32_t rad, d, off, v;
            if (!rip[k].on) continue;
            rad = (ms - rip[k].t) * ripple_v[sp] / 1000u;
            d = isqrt_dist((int)rgb_x[i] - rip[k].x, (int)rgb_y[i] - rip[k].y);
            off = d > rad ? d - rad : rad - d;
            if (off >= RIPPLE_W || rad >= end) continue;
            v = (RIPPLE_W - off) * 65535u / RIPPLE_W * (end - rad) / end;
            if (v > a) a = v;
        }
    }
    return a;
}

static RGB_RAM int ring_pos(int led)
{
    for (int k = 0; k < RGB_RING_LEN; k++) {
        if (rgb_ring[k] == led) return k;
    }
    return -1;
}

/* ---------------------------------------------------------------- scenes (custom, and the built-in effects as one)
 * Every effect is drawn as a scene: the built-in settings become one (rgb_builtin_scene) each frame, so a built-in
 * effect exported as a scene looks exactly the same. The RGB card's brightness is folded into each layer's
 * brightness (layer * card / 255) unless the layer keeps its own (RGB_LFLAG_FIXED / _FIXED_BG). */
static uint8_t rank[RGB_SCENE_LAYERS][RGB_LEDS], rank_n[RGB_SCENE_LAYERS];   /* order along the layer (scanner, chase) */
static uint32_t lay_acc[RGB_SCENE_LAYERS], scene_key = 0xFFFFFFFFu, scene_sum;
static uint8_t first_layer[RGB_LEDS];     /* layers below the topmost opaque one covering an LED are never seen */
static uint16_t fade_ms[RGB_LEDS];        /* the top layer's fade, ms */

static RGB_RAM int in_mask(const rgb_layer_t *L, int i) { return (L->mask[i >> 3] >> (i & 7)) & 1; }

int rgb_scene_check(const rgb_scene_t *s)
{
    if (s->n > RGB_SCENE_LAYERS) return 15;
    for (int l = 0; l < s->n; l++) {
        const rgb_layer_t *L = &s->layer[l];
        const int o = 16 + l * (int)sizeof *L;
        if (L->effect >= RGB_LFX_N) return o + 13;
        if (L->speed >= RGB_SPEEDS) return o + 17;
        if (L->dist < 8) return o + 22;
        if (L->flags & ~RGB_LFLAG_ALL && !(L->effect == RGB_LFX_WPM && (L->flags & ~RGB_LFLAG_ALL) == RGB_LFLAG_GLOW)) return o + 24;
    }
    return -1;
}

/* a layer as the settings the effects above take; bright = the RGB card's brightness */
static RGB_RAM void layer_params(const rgb_layer_t *L, uint8_t bright, kb_rgb_t *r, kb_rgb2_t *r2)
{
    memset(r, 0, sizeof *r);
    memset(r2, 0, sizeof *r2);
    r->flags = RGB_FLAG_ON;
    r->effect = L->effect; r->hue = L->hue; r->sat = L->sat; r->speed = L->speed;
    r->bright = (uint8_t)(L->flags & RGB_LFLAG_FIXED ? L->bright : L->bright * bright / 255u);
    r2->range = L->range; r2->bg_hue = L->bg_hue; r2->bg_sat = L->bg_sat;
    r2->bg_bright = (uint8_t)(L->flags & RGB_LFLAG_FIXED_BG ? L->bg_bright : L->bg_bright * bright / 255u);
    r2->dist = L->dist; r2->fade = L->fade;
}

/* each layer's LEDs in order along its line: x, y or the chain */
static void scene_prepare(const rgb_scene_t *s)
{
    for (int l = 0; l < s->n; l++) {
        const rgb_layer_t *L = &s->layer[l];
        int axis = (L->flags >> 1) & 3, n = 0, x0 = 255, x1 = 0, y0 = 255, y1 = 0;
        for (int i = 0; i < RGB_LEDS; i++) {
            if (!in_mask(L, i)) continue;
            n++;
            if (rgb_x[i] < x0) x0 = rgb_x[i];
            if (rgb_x[i] > x1) x1 = rgb_x[i];
            if (rgb_y[i] < y0) y0 = rgb_y[i];
            if (rgb_y[i] > y1) y1 = rgb_y[i];
        }
        if (axis == 0) axis = x1 - x0 >= y1 - y0 ? 1 : 2;
        rank_n[l] = (uint8_t)n;
        if (axis == 3) {                                   /* the chain: keys, then the ring (up right, down left, strip) */
            int k = 0;
            for (int i = 0; i < RGB_KEY_LEDS; i++) if (in_mask(L, i)) rank[l][i] = (uint8_t)k++;
            for (int q = 0; q < RGB_RING_LEN; q++) if (in_mask(L, rgb_ring[q])) rank[l][rgb_ring[q]] = (uint8_t)k++;
            if (in_mask(L, 103)) rank[l][103] = (uint8_t)k;
        } else {                                           /* by x or y (quarter keys), ties by LED number: one pass */
            uint8_t start[RGB_X_MAX + 2];
            memset(start, 0, sizeof start);
            for (int i = 0; i < RGB_LEDS; i++) if (in_mask(L, i)) start[(axis == 1 ? rgb_x[i] : rgb_y[i]) + 1]++;
            for (int v = 1; v < (int)sizeof start; v++) start[v] = (uint8_t)(start[v] + start[v - 1]);
            for (int i = 0; i < RGB_LEDS; i++) if (in_mask(L, i)) rank[l][i] = start[axis == 1 ? rgb_x[i] : rgb_y[i]]++;
        }
    }
    for (int i = 0; i < RGB_LEDS; i++) {
        uint32_t f = 71;
        first_layer[i] = 0;
        for (int l = 0; l < s->n; l++) {
            const rgb_layer_t *L = &s->layer[l];
            if (!in_mask(L, i)) continue;
            f = L->fade;
            if (L->effect <= RGB_FX_SPIRAL || !(L->flags & RGB_LFLAG_CLEAR)) first_layer[i] = (uint8_t)l;   /* opaque */
        }
        fade_ms[i] = (uint16_t)FADE_MS(f);
    }
}

static uint32_t scene_hash(const rgb_scene_t *s)          /* FNV-1a over what scene_prepare reads */
{
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < sizeof *s; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

/* a layer's clock: phase shifts its cycle (breathe, wave, spiral, scanner, chase) by phase / 256 of a period */
static RGB_RAM uint32_t layer_ms(const rgb_layer_t *L, int sp, uint32_t ms)
{
    const int fx = L->effect;
    uint32_t per = fx == 1 ? breathe_ms[sp] : fx == RGB_FX_WAVE || fx == RGB_FX_SPIRAL ? wave_ms[sp]
                 : fx == RGB_LFX_SCANNER || fx == RGB_LFX_CHASE ? chase_ms[sp] : 0;
    return ms + L->phase * per / 256u;
}

/* the time step of a scene: fading, stars, the scanners' heads. key: a new key starts clean (another effect or scene) */
static RGB_FAST void scene_step(const rgb_scene_t *s, uint32_t key, uint8_t bright, uint32_t ms)
{
    uint32_t dt, sum = scene_hash(s);
    if (key != scene_key) {
        memset(heat, 0, sizeof heat);
        memset(kheat, 0, sizeof kheat);
        memset(rip, 0, sizeof rip);
        memset(lay_acc, 0, sizeof lay_acc);
        fx_ms = ms;
        scene_key = key;
        scene_sum = sum ^ 1u;
    }
    if (sum != scene_sum) {                                /* the layers changed (same effect, other settings) */
        scene_prepare(s);
        scene_sum = sum;
    }
    dt = ms - fx_ms;
    if (dt > 1000u) dt = 1000u;
    fx_ms = ms;
    if (dt) {
        for (int i = 0; i < RGB_LEDS; i++) {                /* each LED fades as its top layer says */
            uint32_t d = dt * 65535u / fade_ms[i];
            heat[i] = (uint16_t)(heat[i] > d ? heat[i] - d : 0);
            kheat[i] = (uint16_t)(kheat[i] > d ? kheat[i] - d : 0);
        }
    }
    heat_sp = 2;                                           /* the heatmap's memory: the first heatmap layer's speed */
    for (int l = s->n - 1; l >= 0; l--) if (s->layer[l].effect == RGB_LFX_HEAT) heat_sp = s->layer[l].speed;
    for (int l = 0; l < s->n; l++) {
        const rgb_layer_t *L = &s->layer[l];
        const int sp = L->speed < RGB_SPEEDS ? L->speed : 2, n = rank_n[l];
        if (!n) continue;
        if (L->effect == RGB_FX_STARS) {                   /* a new star on the k-th LED of the layer, by LED number */
            lay_acc[l] += dt * stars_ps[sp];
            while (lay_acc[l] >= 1000u) {
                uint32_t k = rand32() % (uint32_t)n, c = 0;
                kb_rgb_t r;
                kb_rgb2_t r2;
                lay_acc[l] -= 1000u;
                layer_params(L, bright, &r, &r2);
                for (int i = 0; i < RGB_LEDS; i++) {
                    if (in_mask(L, i) && c++ == k) { heat[i] = 65535u; star_hue[i] = ranged(&r, &r2, rand32() % 256u, 0); break; }
                }
            }
        } else if (L->effect == RGB_LFX_SCANNER && n > 1) {   /* the head goes end to end and back */
            uint32_t per = chase_ms[sp] / 2u, p = layer_ms(L, sp, ms) % (2u * per);
            uint32_t pos = (p < per ? p : 2u * per - p) * (uint32_t)(n - 1) * 2u / per;   /* half LEDs */
            for (int i = 0; i < RGB_LEDS; i++) {
                if (in_mask(L, i) && (uint32_t)rank[l][i] == (pos + 1u) / 2u) heat[i] = 65535u;
            }
        }
    }
    for (int k = 0; k < RIPPLES; k++) {
        if (rip[k].on && ms - rip[k].t > 20000u) rip[k].on = 0;
    }
}

static RGB_RAM void blend(uint8_t out[3], const uint8_t a[3], const uint8_t b[3], uint32_t w)    /* a -> b by w / 65535 */
{
    for (int j = 0; j < 3; j++) out[j] = (uint8_t)((a[j] * (65535u - w) + b[j] * w) / 65535u);
}

static RGB_FAST void render_scene(const rgb_scene_t *s, uint32_t key, uint8_t bright, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    scene_step(s, key, bright, ms);
    for (int l = 0; l < s->n; l++) {
        const rgb_layer_t *L = &s->layer[l];
        const int fx = L->effect, sp = L->speed < RGB_SPEEDS ? L->speed : 2, n = rank_n[l];
        const int clear = (L->flags & RGB_LFLAG_CLEAR) && fx >= RGB_FX_REACTIVE;
        kb_rgb_t r;
        kb_rgb2_t r2;
        const uint32_t t = layer_ms(L, sp, ms);
        uint8_t c[3], bg[3], fg[3];
        uint32_t hmax = 0, wfill = 0;
        layer_params(L, bright, &r, &r2);
        if (fx == RGB_LFX_WPM) wfill = wpm_fill(sp, L->dist);
        if (fx == RGB_LFX_HEAT) {                         /* the layer's most pressed key is the hot end */
            for (int i = 0; i < RGB_KEY_LEDS; i++) if (in_mask(L, i) && press_cnt[i] > hmax) hmax = press_cnt[i];
        }
        if (fx <= 1) colour(fx, r.hue, r.sat, &r, t, c);
        rgb_hsv(r2.bg_hue, r2.bg_sat, level(r2.bg_bright), bg);
        rgb_hsv(r.hue, r.sat, level(r.bright), fg);
        for (int i = 0; i < RGB_LEDS; i++) {
            uint32_t a;
            if (l < first_layer[i] || !in_mask(L, i)) continue;
            if (fx <= 1) { memcpy(px[i], c, 3); continue; }
            if (fx == RGB_LFX_HEAT) {                     /* background colour (cold) -> colour (hot), in a straight line */
                const int w = i < RGB_KEY_LEDS && hmax ? (int)((uint64_t)press_cnt[i] * 255u / hmax) : 0;
                rgb_hsv((uint8_t)(r2.bg_hue + ((int)r.hue - r2.bg_hue) * w / 255),
                        (uint8_t)(r2.bg_sat + ((int)r.sat - r2.bg_sat) * w / 255),
                        level((uint32_t)(r2.bg_bright + ((int)r.bright - r2.bg_bright) * w / 255)), px[i]);
                continue;
            }
            if (fx == RGB_LFX_WPM && (L->flags & RGB_LFLAG_GLOW)) {   /* background (idle) -> colour (full scale) */
                const int w = (int)(wfill * 255u / 65535u);
                rgb_hsv((uint8_t)(r2.bg_hue + ((int)r.hue - r2.bg_hue) * w / 255),
                        (uint8_t)(r2.bg_sat + ((int)r.sat - r2.bg_sat) * w / 255),
                        level((uint32_t)(r2.bg_bright + ((int)r.bright - r2.bg_bright) * w / 255)), px[i]);
                continue;
            }
            if (fx == RGB_LFX_WPM) {                       /* a bar: from one end, or from the middle out */
                const uint32_t m = (uint32_t)(n > 1 ? n - 1 : 1), x = wfill * (uint32_t)n * 256u / 65535u;   /* lit length, 1/256 LED */
                uint32_t k = rank[l][i], e, pos;
                uint8_t lit[3];
                if (L->flags & RGB_LFLAG_REVERSE) k = (uint32_t)n - 1u - k;
                if (L->flags & RGB_LFLAG_RING) {           /* e: half-LEDs from the middle; lit while within x / 2 */
                    e = 2u * k > m ? 2u * k - m : m - 2u * k;
                    a = !e ? (x > 256u ? 256u : x) : x / 2u > (e - 1u) * 128u ? x / 2u - (e - 1u) * 128u : 0;
                    pos = e * 256u / m;
                } else {
                    a = x > k * 256u ? x - k * 256u : 0;
                    pos = k * 256u / m;
                }
                if (a > 256u) a = 256u;
                rgb_hsv((uint8_t)(r.hue - r2.range * pos / 256u), r.sat, level(r.bright), lit);
                if (clear) blend(px[i], px[i], lit, a * 65535u / 256u);
                else blend(px[i], bg, lit, a * 65535u / 256u);
                continue;
            }
            if (fx == RGB_FX_WAVE || fx == RGB_FX_SPIRAL) {
                uint32_t ph = (t % wave_ms[sp]) * 256u / wave_ms[sp];
                uint32_t at = fx == RGB_FX_WAVE ? rgb_x[i] * 256u / (RGB_X_MAX + 1) : rgb_ang[i];
                rgb_hsv(ranged(&r, &r2, (at - ph) & 255u, 1), r.sat, level(r.bright), px[i]);
                continue;
            }
            if (fx == RGB_LFX_CHASE && (L->flags & RGB_LFLAG_RING)) {   /* the zones' Chase: round the whole edge ring */
                int k = ring_pos(i);
                uint32_t head = (t % chase_ms[sp]) * (RGB_RING_LEN * 256u) / chase_ms[sp], back;
                if (k >= 0 && (L->flags & RGB_LFLAG_REVERSE)) k = RGB_RING_LEN - 1 - k;
                back = ((uint32_t)RGB_RING_LEN * 256u + head - (uint32_t)(k < 0 ? 0 : k) * 256u) % (RGB_RING_LEN * 256u);
                a = back < 5u * 256u ? 255u - back * 255u / (5u * 256u) : 0;    /* 5 LEDs of tail, before the curve */
                if (k < 0) a = 0;
                rgb_hsv(r.hue, r.sat, level(r.bright * a / 255u), px[i]);
                continue;
            }
            if (fx == RGB_LFX_CHASE) {                     /* round the layer's LEDs, a 5-LED tail */
                uint32_t len = (uint32_t)(n ? n : 1) * 256u, head = (t % chase_ms[sp]) * len / chase_ms[sp];
                uint32_t back = (len + head - (uint32_t)rank[l][i] * 256u) % len;
                a = back < 5u * 256u ? 65535u - back * 65535u / (5u * 256u) : 0;
            } else {
                a = fx_amount(&r, &r2, i, ms);
            }
            {
                uint8_t st[3];
                const uint8_t *f = fg;
                if (fx == RGB_FX_STARS) { rgb_hsv(star_hue[i], r.sat, level(r.bright), st); f = st; }
                if (clear) blend(px[i], px[i], f, a);      /* over the layers below */
                else blend(px[i], bg, f, a);
            }
        }
    }
}

/* the built-in settings as a scene (docs/SCENES.md "Built-in effects"): the keys (and every LED a zone doesn't take
 * over), then a layer per zone with its own mode. Starlight: LED 103 (out of sight) never gets a star. */
void rgb_builtin_scene(const kb_rgb_t *r, const kb_rgb2_t *r2, rgb_scene_t *s)
{
    const int fx = r->effect == RGB_FX_CUSTOM ? 0 : r->effect, sp = r->speed < RGB_SPEEDS ? r->speed : 2;
    static const char name[] = "Built-in";
    rgb_layer_t *L;
    memset(s, 0, sizeof *s);
    memcpy(s->name, name, sizeof name - 1);
    L = &s->layer[s->n++];                                  /* the keys */
    memset(L->mask, 0xFF, sizeof L->mask);
    L->effect = (uint8_t)fx; L->hue = r->hue; L->sat = r->sat; L->bright = 255; L->speed = (uint8_t)sp;
    L->range = r2->range; L->bg_hue = r2->bg_hue; L->bg_sat = r2->bg_sat; L->bg_bright = r2->bg_bright;
    L->dist = r2->dist; L->fade = r2->fade; L->flags = RGB_LFLAG_FIXED_BG;
    if (fx == RGB_FX_STARS) {                               /* stars land on LEDs 0-102 only: 103 shows the background */
        L->mask[12] &= (uint8_t)~0x80u;
        s->layer[s->n] = *L;
        L = &s->layer[s->n++];
        memset(L->mask, 0, sizeof L->mask);
        L->mask[12] = 0x80u;
        L->effect = RGB_FX_REACTIVE;                        /* never pressed: its background */
    }
    for (int z = 0; z < RGB_ZONES; z++) {
        const uint8_t m = r->zone[z].mode, zb = r2->zx[z].bright;
        int any = 0;
        if (m == RGB_ZONE_FOLLOW) continue;
        L = &s->layer[s->n];
        memset(L, 0, sizeof *L);
        for (int i = RGB_KEY_LEDS; i < RGB_LEDS; i++) {
            if (rgb_zone_of(r, i) == z + 1) { L->mask[i >> 3] |= (uint8_t)(1u << (i & 7)); any = 1; }
        }
        if (!any) continue;
        s->n++;
        L->effect = m == RGB_ZONE_BREATHE ? 1 : m == RGB_ZONE_CHASE ? RGB_LFX_CHASE : 0;
        L->hue = r->zone[z].hue; L->sat = r->zone[z].sat;
        L->bright = m == RGB_ZONE_OFF ? 0 : zb ? zb : 255;
        L->speed = (uint8_t)(r2->zx[z].speed && r2->zx[z].speed <= RGB_SPEEDS ? r2->zx[z].speed - 1 : sp);
        L->dist = r2->dist; L->fade = r2->fade;
        L->flags = (uint8_t)((m == RGB_ZONE_OFF || zb ? RGB_LFLAG_FIXED : 0) |
                             (m == RGB_ZONE_CHASE ? RGB_LFLAG_RING | (r2->zx[z].flags & RGB_ZX_REVERSE ? RGB_LFLAG_REVERSE : 0) : 0));
    }
}

/* the lighting as set, before the colour balance */
static RGB_FAST void render_raw(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    static rgb_scene_t built;
    const rgb_scene_t *s = 0;
    uint32_t key;
    int lit = r->bright != 0;
    memset(px, 0, RGB_LEDS * 3);
    for (int z = 0; z < RGB_ZONES; z++) {
        const uint8_t zb = r2 && r2->zx[z].bright ? r2->zx[z].bright : r->bright;
        if (r->zone[z].mode != RGB_ZONE_FOLLOW && r->zone[z].mode != RGB_ZONE_OFF && zb) lit = 1;
    }
    if (!(r->flags & RGB_FLAG_ON) || !lit || !r2) return;
    if (r->effect == RGB_FX_CUSTOM) {                      /* a scene: its layers decide every LED */
        s = rgb_scene_get(r2->scene);
        if (s && !s->n) s = 0;                             /* an empty scene: plain colour */
    }
    if (s) {
        key = 0x80000000u | (rgb_scene_version() << 2) | r2->scene;
    } else {
        rgb_builtin_scene(r, r2, &built);
        s = &built;
        key = 0x100u + (r->effect == RGB_FX_CUSTOM ? 0u : r->effect);
    }
    heat_tick(ms);
    wpm_tick(ms);
    render_scene(s, key, r->bright, ms, px);
}

static RGB_RAM void balance(const kb_rgb_t *r, uint8_t px[RGB_LEDS][3])
{
    for (int i = 0; i < RGB_LEDS; i++) {                   /* colour balance */
        for (int j = 0; j < 3; j++) px[i][j] = (uint8_t)(px[i][j] * (255u - r->wb_cut[j]) / 255u);
    }
}

RGB_FAST void rgb_render(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    memset(px, 0, RGB_LEDS * 3);
    if (!(r->flags & RGB_FLAG_ON) || !r2) return;
    render_raw(r, r2, ms, px);
    balance(r, px);
}

/* ---------------------------------------------------------------- start-up lighting (rgb_core.h) */
static uint32_t intro_t0, intro_len;
static uint8_t intro_on, intro_frozen_ok, intro_kick, intro_dmax;
static uint8_t intro_px[RGB_LEDS][3];      /* a scene intro's last frame, faded into the lighting */
static uint8_t intro_dist[RGB_LEDS];       /* quarter keys from Space (ripple) */

void rgb_intro_start(uint32_t ms, uint32_t len_ms)
{
    const int sp = rgb_led_of_key[83];                     /* Space */
    intro_on = len_ms != 0;
    intro_t0 = ms;
    intro_len = len_ms;
    intro_frozen_ok = 0;
    intro_kick = 1;                                        /* the task draws at once */
    intro_dmax = 1;
    for (int i = 0; i < RGB_LEDS; i++) {
        const int dx = (int)rgb_x[i] - (sp == 0xFF ? 38 : rgb_x[sp]), dy = (int)rgb_y[i] - (sp == 0xFF ? 25 : rgb_y[sp]);
        const uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
        uint32_t d = 0;
        while ((d + 1u) * (d + 1u) <= d2) d++;
        intro_dist[i] = (uint8_t)(d > 255u ? 255u : d);
        if (intro_dist[i] > intro_dmax) intro_dmax = intro_dist[i];
    }
}

int rgb_intro_playing(void) { return intro_on; }

/* the intro's own picture at p (0-65535 of its main part) over the lighting px: in place */
static RGB_FAST void intro_overlay(const kb_rgb_t *r, int kind, uint32_t p, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    uint8_t fg[3];
    static const uint8_t black[3] = {0, 0, 0};
    rgb_hsv(r->hue, r->sat, level(r->bright), fg);
    for (int i = 0; i < RGB_LEDS; i++) {
        int32_t d;
        if (kind == RGB_INTRO_CHASE) {
            int k = -1;
            for (int q = 0; q < RGB_RING_LEN; q++) if (rgb_ring[q] == i) { k = q; break; }
            if (p < 32768u) {                              /* first half: the ring fills, the keys dark */
                if (k >= 0 && (uint32_t)k * 32768u < p * RGB_RING_LEN) memcpy(px[i], fg, 3);
                else if (i < RGB_KEY_LEDS || k >= 0) memset(px[i], 0, 3);
            } else {                                       /* second half: the keys fade in, the ring into its own */
                const uint32_t w = (p - 32768u) * 2u;
                if (k >= 0) blend(px[i], fg, px[i], w > 65535u ? 65535u : w);
                else if (i < RGB_KEY_LEDS) blend(px[i], black, px[i], w > 65535u ? 65535u : w);
            }
            continue;
        }
        if (kind == RGB_INTRO_RIPPLE) d = (int32_t)(p * (intro_dmax + 1u + 12u) / 65536u) - intro_dist[i];   /* behind the ring front */
        else d = (int32_t)(p * (RGB_X_MAX + 1u + 12u) / 65536u) - rgb_x[i];                    /* behind the band front */
        if (d < 0) { memset(px[i], 0, 3); continue; }      /* not reached yet: dark */
        if (kind == RGB_INTRO_RAINBOW) {                   /* a turning rainbow across the board */
            rgb_hsv((uint8_t)(rgb_x[i] * 256u / (RGB_X_MAX + 1u) - ms / 4u), 255, level(r->bright), px[i]);
            continue;
        }
        if (d < 12) blend(px[i], px[i], fg, (uint32_t)(12 - d) * 65535u / 12u);   /* the band / ring: the colour */
    }
}

RGB_FAST void rgb_frame(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    const uint32_t t = ms - intro_t0;
    const int kind = r2 ? r2->intro : 0;
    uint32_t fade, main_len;
    memset(px, 0, RGB_LEDS * 3);
    if (!(r->flags & RGB_FLAG_ON) || !r2) return;
    if (!intro_on || !kind || kind >= RGB_INTRO_N || t >= intro_len) {
        intro_on = 0;
        rgb_render(r, r2, ms, px);
        return;
    }
    fade = intro_len / 4u > 600u ? 600u : intro_len / 4u;  /* the last part: into the lighting */
    main_len = intro_len - fade;
    if (kind < RGB_INTRO_WIPE) {                           /* a scene from its start, its last frame faded out */
        const rgb_scene_t *s = rgb_scene_get(kind - RGB_INTRO_SCENE1);
        if (t < main_len && s && s->n) {
            heat_tick(ms);
            wpm_tick(ms);
            render_scene(s, 0x40000000u | (rgb_scene_version() << 2) | (uint32_t)(kind - RGB_INTRO_SCENE1), r->bright,
                         t, px);
            memcpy(intro_px, px, sizeof intro_px);
            intro_frozen_ok = 1;
        } else {
            render_raw(r, r2, ms, px);
            if (intro_frozen_ok) {
                const uint32_t w = t < main_len ? 0u : (t - main_len) * 65535u / (fade ? fade : 1u);
                for (int i = 0; i < RGB_LEDS; i++) blend(px[i], intro_px[i], px[i], w);
            }
        }
    } else {
        uint8_t under[RGB_LEDS][3];
        render_raw(r, r2, ms, px);
        if (t < main_len) {
            intro_overlay(r, kind, t * 65536u / main_len, ms, px);
        } else {                                           /* the intro's end picture into the lighting */
            const uint32_t w = (t - main_len) * 65535u / (fade ? fade : 1u);
            memcpy(under, px, sizeof under);
            intro_overlay(r, kind, 65535u, ms, px);
            for (int i = 0; i < RGB_LEDS; i++) blend(px[i], px[i], under[i], w);
        }
    }
    balance(r, px);
}

static RGB_RAM int animating(const kb_rgb_t *r)
{
    if (r->effect != 0) return 1;
    for (int z = 0; z < RGB_ZONES; z++) {
        if (r->zone[z].mode == RGB_ZONE_BREATHE || r->zone[z].mode == RGB_ZONE_CHASE) return 1;
    }
    return 0;
}

RGB_FAST uint32_t rgb_cap(uint8_t px[RGB_LEDS][3], uint8_t power)
{
    uint32_t sum = 0, cap = rgb_cap_ma(power);
    for (int i = 0; i < RGB_LEDS; i++) sum += (uint32_t)px[i][0] + px[i][1] + px[i][2];
    if (cap && sum * RGB_MA_PER_CH > cap * 255u) {
        uint32_t k = (uint32_t)((uint64_t)cap * 255u * 65536u / (sum * RGB_MA_PER_CH));   /* 16.16 scale, < 1 */
        sum = 0;
        for (int i = 0; i < RGB_LEDS; i++) {
            for (int j = 0; j < 3; j++) {
                px[i][j] = (uint8_t)(px[i][j] * k >> 16);
                sum += px[i][j];
            }
        }
    }
    return (sum * RGB_MA_PER_CH + 127u) / 255u;
}

/* WS2812 order: green, red, blue, MSB first; one SPI byte per bit. Four bits at a time from a table (the 4 encoded
 * bytes as one little-endian word); on the keyboard the encoder and its table sit in RAM, so a frame doesn't wait on
 * flash fetches (the screen's font reads keep evicting the cache). out must be 4-byte aligned. */
#define B_(n, bit) ((n) & (bit) ? 0xF0u : 0xC0u)
#define E_(n) (B_(n, 8) | B_(n, 4) << 8 | B_(n, 2) << 16 | B_(n, 1) << 24)
static uint32_t enc_tab[16] = {E_(0), E_(1), E_(2), E_(3), E_(4), E_(5), E_(6), E_(7),     /* RAM (.data) */
                               E_(8), E_(9), E_(10), E_(11), E_(12), E_(13), E_(14), E_(15)};

RGB_FAST void rgb_encode(const uint8_t px[RGB_LEDS][3], uint8_t out[RGB_BYTES])
{
    uint32_t *o = (uint32_t *)(void *)out;
    const uint32_t *t = enc_tab;
    for (int i = 0; i < RGB_LEDS; i++) {
        const uint8_t g = px[i][1], r = px[i][0], b = px[i][2];
        o[0] = t[g >> 4]; o[1] = t[g & 15];
        o[2] = t[r >> 4]; o[3] = t[r & 15];
        o[4] = t[b >> 4]; o[5] = t[b & 15];
        o += 6;
    }
}

/* ---------------------------------------------------------------- task */
static const rgb_port_t *P;
static uint8_t g_px[RGB_LEDS][3];
static uint8_t g_buf[RGB_BYTES] __attribute__((aligned(4)));   /* DMA source */
static kb_rgb_t g_last;
static kb_rgb2_t g_last2;
static uint32_t g_sent_at, g_ma, g_frames, g_power_at, g_test_until;
static int g_have_last, g_powered, g_dark_sent, g_test = -1, g_force;
static int g_ind = -1;
static uint8_t g_ind_c[3];

void rgb_init(const rgb_port_t *port)
{
    P = port;
    g_have_last = g_powered = g_dark_sent = g_force = 0;
    g_test = -1;
    g_frames = g_ma = 0;
    if (P) P->power(0);
}

void rgb_indicator(int led, const uint8_t c[3])
{
    if (led < 0 || led >= RGB_LEDS) led = -1;
    if (led == g_ind && (led < 0 || (c[0] == g_ind_c[0] && c[1] == g_ind_c[1] && c[2] == g_ind_c[2]))) return;
    g_ind = led;
    if (led >= 0) { g_ind_c[0] = c[0]; g_ind_c[1] = c[1]; g_ind_c[2] = c[2]; }
    g_force = 1;
}

int rgb_test(int led, uint32_t ms)
{
    g_test = led >= 0 && led < RGB_LEDS ? led : -1;
    g_test_until = ms + RGB_TEST_MS;
    g_force = 1;
    return g_test;
}

/* memcmp / struct copies without the library (it sits in flash): rgb_task runs every millisecond */
static RGB_RAM int differ(const void *a, const void *b, uint32_t n)
{
    const uint8_t *x = a, *y = b;
    while (n--) if (*x++ != *y++) return 1;
    return 0;
}

static RGB_RAM void copy(void *d, const void *s, uint32_t n)
{
    uint8_t *x = d;
    const uint8_t *y = s;
    while (n--) *x++ = *y++;
}

/* every millisecond: in RAM, so the usual "nothing to do" pass doesn't wait on flash fetches */
RGB_FAST void rgb_task(uint32_t ms, const kb_rgb_t *r, const kb_rgb2_t *r2)
{
    int on, changed, anim;
    if (!P || P->busy()) return;
    if (g_test >= 0 && (int32_t)(ms - g_test_until) >= 0) {   /* the page went away mid-test: back to normal */
        g_test = -1;
        g_force = 1;
    }
    on = g_test >= 0 || g_ind >= 0 || ((r->flags & RGB_FLAG_ON) && r->bright);
    anim = g_test < 0 && (r->flags & RGB_FLAG_ON) && r->bright && (animating(r) || intro_on);
    changed = g_force || intro_kick || !g_have_last || differ(&g_last, r, sizeof g_last) || differ(&g_last2, r2, sizeof g_last2);
    if (!on) {
        /* off: one dark frame (LEDs latch the last colour), then the supply off */
        if (g_powered && !g_dark_sent) {
            memset(g_px, 0, sizeof g_px);
            rgb_encode((const uint8_t (*)[3])g_px, g_buf);
            P->send(g_buf, RGB_BYTES);
            g_dark_sent = 1;
            g_frames++;
            g_ma = 0;
        } else if (g_powered) {
            P->power(0);
            g_powered = 0;
        }
        copy(&g_last, r, sizeof g_last);
        g_have_last = 1;
        g_force = 0;
        return;
    }
    if (!changed && ms - g_sent_at < (anim ? RGB_FRAME_MS : RGB_REFRESH_MS)) return;
    if (!g_powered) {                              /* supply on; the first frame a little later, once it is up */
        P->power(1);
        g_powered = 1;
        g_power_at = ms;
        return;
    }
    if (ms - g_power_at < 2u) return;
    g_dark_sent = 0;
    if (g_test >= 0) {                             /* LED finder: only that one, white, dim */
        memset(g_px, 0, sizeof g_px);
        memset(g_px[g_test], RGB_TEST_LEVEL, 3);
    } else if ((r->flags & RGB_FLAG_ON) && r->bright) {
        rgb_frame(r, r2, ms, g_px);
        intro_kick = 0;
    } else {
        memset(g_px, 0, sizeof g_px);              /* lighting off: only the indicator */
    }
    if (g_test < 0 && g_ind >= 0) copy(g_px[g_ind], g_ind_c, 3);
    g_ma = rgb_cap(g_px, r->power);
    rgb_encode((const uint8_t (*)[3])g_px, g_buf);
    P->send(g_buf, RGB_BYTES);
    g_sent_at = ms;
    copy(&g_last, r, sizeof g_last);
    copy(&g_last2, r2, sizeof g_last2);
    g_have_last = 1;
    g_force = 0;
    g_frames++;
}

uint32_t rgb_last_ma(void) { return g_ma; }
uint32_t rgb_frames(void) { return g_frames; }
