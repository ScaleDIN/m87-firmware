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
    r->flags = 0;          /* off until turned on (Fn+Bksp or the page) */
    r->effect = 0;
    r->hue = 0;
    r->sat = 0;            /* white */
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
static uint8_t rip_next, fx_last;
static uint32_t fx_ms, rnd = 0x9E3779B9u, star_acc;
static int fx_have;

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
    for (unsigned i = 0; i < sizeof r2->reserved; i++) {
        if (r2->reserved[i]) return 17 + (int)i;
    }
    return -1;
}

static RGB_RAM uint32_t rand32(void)              /* xorshift32 */
{
    rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
    return rnd;
}

void rgb_press(int key, uint32_t ms)
{
    uint8_t led;
    if (key < 0 || key >= RGB_KEY_IDX || (led = rgb_led_of_key[key]) == 0xFF) return;
    kheat[led] = 65535u;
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

/* time step for the stateful effects (4-6): decay, new stars, old ripples out */
static RGB_RAM void fx_step(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms)
{
    const int sp = r->speed < RGB_SPEEDS ? r->speed : 2;
    uint32_t dt;
    if (!fx_have || r->effect != fx_last) {    /* a new effect starts clean */
        memset(heat, 0, sizeof heat);
        memset(kheat, 0, sizeof kheat);
        memset(rip, 0, sizeof rip);
        fx_have = 1;
        fx_last = r->effect;
        fx_ms = ms;
        star_acc = 0;
    }
    dt = ms - fx_ms;
    if (dt > 1000u) dt = 1000u;
    fx_ms = ms;
    if (dt) {
        uint32_t d = dt * 65535u / FADE_MS(r2->fade);
        for (int i = 0; i < RGB_LEDS; i++) {
            heat[i] = (uint16_t)(heat[i] > d ? heat[i] - d : 0);
            kheat[i] = (uint16_t)(kheat[i] > d ? kheat[i] - d : 0);
        }
    }
    if (r->effect == RGB_FX_STARS) {
        star_acc += dt * stars_ps[sp];
        while (star_acc >= 1000u) {
            uint32_t k = rand32() % (RGB_LEDS - 1);             /* not LED 103 (not visible) */
            star_acc -= 1000u;
            heat[k] = 65535u;
            star_hue[k] = ranged(r, r2, rand32() % 256u, 0);
        }
    }
    for (int k = 0; k < RIPPLES; k++) {
        if (rip[k].on && (ms - rip[k].t) * ripple_v[sp] / 1000u > (uint32_t)r2->dist + RIPPLE_W) rip[k].on = 0;
    }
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

/* ---------------------------------------------------------------- custom scenes */
static uint8_t rank[RGB_SCENE_LAYERS][RGB_LEDS], rank_n[RGB_SCENE_LAYERS];   /* order along the layer (scanner, chase) */
static uint32_t lay_acc[RGB_SCENE_LAYERS], scene_ver = 0xFFFFFFFFu;
static uint8_t first_layer[RGB_LEDS];     /* layers below the topmost opaque one covering an LED are never seen */
static uint16_t fade_step[RGB_LEDS];      /* the top layer's fade: heat lost per ms, 65535 / fade ms */
static int scene_idx = -1;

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
        if (L->flags & ~7u) return o + 24;
    }
    return -1;
}

/* a layer as the settings the effects above take */
static RGB_RAM void layer_params(const rgb_layer_t *L, kb_rgb_t *r, kb_rgb2_t *r2)
{
    memset(r, 0, sizeof *r);
    memset(r2, 0, sizeof *r2);
    r->flags = RGB_FLAG_ON;
    r->effect = L->effect; r->hue = L->hue; r->sat = L->sat; r->bright = L->bright; r->speed = L->speed;
    r2->range = L->range; r2->bg_hue = L->bg_hue; r2->bg_sat = L->bg_sat; r2->bg_bright = L->bg_bright;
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
        lay_acc[l] = 0;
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
        fade_step[i] = (uint16_t)(65535u / FADE_MS(f));
    }
}

/* the time step of a scene: fading, stars, the scanners' heads */
static RGB_FAST void scene_step(const rgb_scene_t *s, uint32_t ms)
{
    uint32_t dt;
    if (!fx_have || fx_last != RGB_FX_CUSTOM || scene_idx != (int)(s - rgb_scene_get(0)) || scene_ver != rgb_scene_version()) {
        memset(heat, 0, sizeof heat);
        memset(kheat, 0, sizeof kheat);
        memset(rip, 0, sizeof rip);
        fx_have = 1;
        fx_last = RGB_FX_CUSTOM;
        fx_ms = ms;
        scene_idx = (int)(s - rgb_scene_get(0));
        scene_ver = rgb_scene_version();
        scene_prepare(s);
    }
    dt = ms - fx_ms;
    if (dt > 1000u) dt = 1000u;
    fx_ms = ms;
    if (dt) {
        for (int i = 0; i < RGB_LEDS; i++) {                /* each LED fades as its top layer says */
            uint32_t d = dt * fade_step[i];
            heat[i] = (uint16_t)(heat[i] > d ? heat[i] - d : 0);
            kheat[i] = (uint16_t)(kheat[i] > d ? kheat[i] - d : 0);
        }
    }
    for (int l = 0; l < s->n; l++) {
        const rgb_layer_t *L = &s->layer[l];
        const int sp = L->speed < RGB_SPEEDS ? L->speed : 2, n = rank_n[l];
        if (!n) continue;
        if (L->effect == RGB_FX_STARS) {
            lay_acc[l] += dt * stars_ps[sp];
            while (lay_acc[l] >= 1000u) {
                uint32_t k = rand32() % (uint32_t)n;
                kb_rgb_t r;
                kb_rgb2_t r2;
                lay_acc[l] -= 1000u;
                layer_params(L, &r, &r2);
                for (int i = 0; i < RGB_LEDS; i++) {
                    if (in_mask(L, i) && rank[l][i] == k) { heat[i] = 65535u; star_hue[i] = ranged(&r, &r2, rand32() % 256u, 0); break; }
                }
            }
        } else if (L->effect == RGB_LFX_SCANNER && n > 1) {   /* the head goes end to end and back */
            uint32_t per = chase_ms[sp] / 2u, p = ms % (2u * per);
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

static RGB_FAST void render_scene(const rgb_scene_t *s, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    scene_step(s, ms);
    for (int l = 0; l < s->n; l++) {
        const rgb_layer_t *L = &s->layer[l];
        const int fx = L->effect, sp = L->speed < RGB_SPEEDS ? L->speed : 2, n = rank_n[l];
        const int clear = (L->flags & RGB_LFLAG_CLEAR) && fx >= RGB_FX_REACTIVE;
        kb_rgb_t r;
        kb_rgb2_t r2;
        uint8_t c[3], bg[3], fg[3];
        layer_params(L, &r, &r2);
        if (fx <= 1) colour(fx, L->hue, L->sat, &r, ms, c);
        rgb_hsv(L->bg_hue, L->bg_sat, level(L->bg_bright), bg);
        rgb_hsv(L->hue, L->sat, level(L->bright), fg);
        for (int i = 0; i < RGB_LEDS; i++) {
            uint32_t a;
            if (l < first_layer[i] || !in_mask(L, i)) continue;
            if (fx <= 1) { memcpy(px[i], c, 3); continue; }
            if (fx == RGB_FX_WAVE || fx == RGB_FX_SPIRAL) {
                uint32_t ph = (ms % wave_ms[sp]) * 256u / wave_ms[sp];
                uint32_t at = fx == RGB_FX_WAVE ? rgb_x[i] * 256u / (RGB_X_MAX + 1) : rgb_ang[i];
                rgb_hsv(ranged(&r, &r2, (at - ph) & 255u, 1), L->sat, level(L->bright), px[i]);
                continue;
            }
            if (fx == RGB_LFX_CHASE) {                     /* round the layer's LEDs, a 5-LED tail */
                uint32_t len = (uint32_t)(n ? n : 1) * 256u, head = (ms % chase_ms[sp]) * len / chase_ms[sp];
                uint32_t back = (len + head - (uint32_t)rank[l][i] * 256u) % len;
                a = back < 5u * 256u ? 65535u - back * 65535u / (5u * 256u) : 0;
            } else {
                a = fx_amount(&r, &r2, i, ms);
            }
            {
                uint8_t st[3];
                const uint8_t *f = fg;
                if (fx == RGB_FX_STARS) { rgb_hsv(star_hue[i], L->sat, level(L->bright), st); f = st; }
                if (clear) blend(px[i], px[i], f, a);      /* over the layers below */
                else blend(px[i], bg, f, a);
            }
        }
    }
}

RGB_FAST void rgb_render(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t ms, uint8_t px[RGB_LEDS][3])
{
    uint8_t c[1 + RGB_ZONES][3], bg[3], fg[3];
    const int fx = r->effect, sp = r->speed < RGB_SPEEDS ? r->speed : 2;
    memset(px, 0, RGB_LEDS * 3);
    uint8_t zb[RGB_ZONES];                                 /* each zone's brightness and speed (rgb2.zx, 0 = the keys') */
    int zsp[RGB_ZONES], lit = r->bright != 0;
    for (int z = 0; z < RGB_ZONES; z++) {
        zb[z] = r2 && r2->zx[z].bright ? r2->zx[z].bright : r->bright;
        zsp[z] = r2 && r2->zx[z].speed && r2->zx[z].speed <= RGB_SPEEDS ? r2->zx[z].speed - 1 : sp;
        if (r->zone[z].mode != RGB_ZONE_FOLLOW && r->zone[z].mode != RGB_ZONE_OFF && zb[z]) lit = 1;
    }
    if (!(r->flags & RGB_FLAG_ON) || !lit) return;
    if (fx == RGB_FX_CUSTOM) {                             /* a scene: its layers decide every LED */
        const rgb_scene_t *s = rgb_scene_get(r2->scene);
        if (s && s->n) {
            render_scene(s, ms, px);
            for (int i = 0; i < RGB_LEDS; i++) {
                for (int j = 0; j < 3; j++) px[i][j] = (uint8_t)(px[i][j] * r->bright / 255u * (255u - r->wb_cut[j]) / 255u);
            }
            return;
        }
        fx_have = 0;                                       /* an empty scene: plain colour */
    }
    if (fx >= RGB_FX_REACTIVE && fx != RGB_FX_CUSTOM) {
        fx_step(r, r2, ms);
        rgb_hsv(r2->bg_hue, r2->bg_sat, level(r2->bg_bright), bg);
        rgb_hsv(r->hue, r->sat, level(r->bright), fg);
    } else {
        fx_have = 0;
    }
    if (fx <= 1 || fx == RGB_FX_CUSTOM) colour(fx == 1, r->hue, r->sat, r, ms, c[0]);
    for (int z = 0; z < RGB_ZONES; z++) {
        const uint8_t m = r->zone[z].mode;
        if (m == RGB_ZONE_OFF) memset(c[1 + z], 0, 3);
        else if (m == RGB_ZONE_OWN || m == RGB_ZONE_BREATHE)
            rgb_hsv(r->zone[z].hue, r->zone[z].sat, level(m == RGB_ZONE_BREATHE ? breath_of(zb[z], zsp[z], ms) : zb[z]), c[1 + z]);
    }
    for (int i = 0; i < RGB_LEDS; i++) {
        const int z = rgb_zone_of(r, i);
        const uint8_t m = z ? r->zone[z - 1].mode : RGB_ZONE_FOLLOW;
        if (m == RGB_ZONE_CHASE) {                         /* a light with a tail running round the edge ring */
            int k = ring_pos(i);
            const int zs = zsp[z - 1];
            uint32_t head = (ms % chase_ms[zs]) * (RGB_RING_LEN * 256u) / chase_ms[zs];   /* ring position, 8.8 */
            if (k >= 0 && r2 && (r2->zx[z - 1].flags & RGB_ZX_REVERSE)) k = RGB_RING_LEN - 1 - k;   /* the other way round */
            uint32_t back = ((uint32_t)RGB_RING_LEN * 256u + head - (uint32_t)(k < 0 ? 0 : k) * 256u) % (RGB_RING_LEN * 256u);
            uint32_t a = back < 5u * 256u ? 255u - back * 255u / (5u * 256u) : 0;          /* 5 LEDs of tail */
            if (k < 0) a = 0;
            rgb_hsv(r->zone[z - 1].hue, r->zone[z - 1].sat, level(zb[z - 1] * a / 255u), px[i]);
        } else if (m != RGB_ZONE_FOLLOW) {
            memcpy(px[i], c[z], 3);
        } else if (fx <= 1 || fx == RGB_FX_CUSTOM) {
            memcpy(px[i], c[0], 3);
        } else if (fx == RGB_FX_WAVE || fx == RGB_FX_SPIRAL) {
            uint32_t ph = (ms % wave_ms[sp]) * 256u / wave_ms[sp];
            uint32_t at = fx == RGB_FX_WAVE ? rgb_x[i] * 256u / (RGB_X_MAX + 1) : rgb_ang[i];
            rgb_hsv(ranged(r, r2, (at - ph) & 255u, 1), r->sat, level(r->bright), px[i]);
        } else {                                           /* 4-6: the colour over the background */
            uint32_t a = fx_amount(r, r2, i, ms);
            uint8_t st[3];
            const uint8_t *f = fg;
            if (fx == RGB_FX_STARS) {
                rgb_hsv(star_hue[i], r->sat, level(r->bright), st);
                f = st;
            }
            for (int j = 0; j < 3; j++) px[i][j] = (uint8_t)((bg[j] * (65535u - a) + f[j] * a) / 65535u);
        }
    }
    for (int i = 0; i < RGB_LEDS; i++) {                   /* colour balance */
        for (int j = 0; j < 3; j++) px[i][j] = (uint8_t)(px[i][j] * (255u - r->wb_cut[j]) / 255u);
    }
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
    anim = g_test < 0 && (r->flags & RGB_FLAG_ON) && r->bright && animating(r);
    changed = g_force || !g_have_last || differ(&g_last, r, sizeof g_last) || differ(&g_last2, r2, sizeof g_last2);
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
        rgb_render(r, r2, ms, g_px);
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
