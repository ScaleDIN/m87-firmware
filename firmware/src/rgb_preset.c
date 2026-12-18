/* rgb_preset.c - see rgb_preset.h */
#include <string.h>
#include "rgb_preset.h"
#include "rgb_core.h"

#define HDR  16u
#define PBODY (RGB_PRESETS * RGB_PRESET_SIZE)
#define SBODY (RGB_SCENES * (uint32_t)sizeof(rgb_scene_t))
#define BODY (PBODY + SBODY)
#define BODY_V1 (RGB_PRESETS * RGB_PRESET_V1_SIZE)
#define PBODY_V3 (RGB_PRESETS * RGB_PRESET_V3_SIZE)
typedef char scene_size_check[(sizeof(rgb_scene_t) == 224) ? 1 : -1];
#define SCENE_V4 216u                                      /* a scene before version 5: 25-byte layers, no phase */
#define SBODY_V4 (RGB_SCENES * SCENE_V4)
#define L2   (1 + RGB_PRESET_NAME + RGB_PRESET_LOOK)       /* look2 in a slot */
#define SECTOR 0x1000u

const uint8_t rgb_preset_look_idx[RGB_PRESET_LOOK] = {1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 22, 23, 24};

static const kb_cfg_hal_t *hal;
static uint8_t body[BODY] __attribute__((aligned(4)));     /* presets, then the scenes */
static uint8_t stage[sizeof(rgb_scene_t)];
static int stage_scene = -1;
static uint32_t scene_ver;
static int source;                        /* 0 none, 1 A, 2 B */
static uint32_t seq;

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }
static uint32_t sector(int s) { return RGB_PRESET_BASE + (uint32_t)(s - 1) * SECTOR; }

static void look_to(const uint8_t *look, kb_rgb_t *r)
{
    for (int k = 0; k < RGB_PRESET_LOOK; k++) ((uint8_t *)r)[rgb_preset_look_idx[k]] = look[k];
}

static int load(int s, uint8_t *b, uint32_t *sq)
{
    uint8_t h[HDR];
    uint32_t ver, len;
    hal->read(sector(s), h, HDR);
    ver = get16(h + 4);
    len = get16(h + 6);
    if (get32(h) != RGB_PRESET_MAGIC || !((ver == 5 && len == BODY) || (ver == 4 && len == PBODY + SBODY_V4) ||
                                          (ver == 3 && len == PBODY_V3 + SBODY_V4) ||
                                          (ver == 2 && len == PBODY_V3) || (ver == 1 && len == BODY_V1))) return 0;
    memset(b, 0, BODY);                           /* older records: no scenes */
    hal->read(sector(s) + HDR, b, len);
    if (kb_cfg_crc32(0, b, len) != get32(h + 12)) return 0;
    if (ver < 4) {                                /* shorter slots: spread out (backwards, they overlap; not memmove:
                                                   * libc's pulls a RAM helper out of JAL range), scene 0xFF */
        const uint32_t osz = ver == 1 ? RGB_PRESET_V1_SIZE : RGB_PRESET_V3_SIZE;
        if (ver == 3) {                           /* the scenes first: they move up by the 8 new bytes */
            for (int i = (int)SBODY_V4 - 1; i >= 0; i--) b[PBODY + i] = b[PBODY_V3 + i];
        }
        memset(b + RGB_PRESETS * osz, 0, PBODY - RGB_PRESETS * osz);
        for (int k = RGB_PRESETS - 1; k >= 0; k--) {
            uint8_t *d = b + k * RGB_PRESET_SIZE;
            for (int i = (int)osz - 1; i >= 0; i--) d[i] = b[k * osz + i];
            for (uint32_t i = osz; i < RGB_PRESET_SIZE; i++) d[i] = 0;
            if (!d[0]) continue;
            d[RGB_PRESET_SCENE] = RGB_PRESET_KEEP;
            if (ver == 1) {                       /* no look2: from the preset's own look */
                kb_rgb_t r;
                kb_rgb2_t r2;
                rgb_defaults(&r);
                look_to(d + 1 + RGB_PRESET_NAME, &r);
                rgb2_defaults(&r2, &r);
                memcpy(d + L2, &r2.range, RGB_PRESET_LOOK2);
            }
        }
    }
    if (ver == 3 || ver == 4) {                   /* 216-byte scenes: each layer gets its phase byte (0), backwards */
        for (int k = RGB_SCENES - 1; k >= 0; k--) {
            uint8_t *d = b + PBODY + (uint32_t)k * sizeof(rgb_scene_t);
            const uint8_t *o = b + PBODY + (uint32_t)k * SCENE_V4;
            for (int l = RGB_SCENE_LAYERS - 1; l >= 0; l--) {
                d[16 + l * 26 + 25] = 0;
                for (int i = 24; i >= 0; i--) d[16 + l * 26 + i] = o[16 + l * 25 + i];
            }
            for (int i = 15; i >= 0; i--) d[i] = o[i];
        }
    }
    *sq = get32(h + 8);
    return 1;
}

void rgb_preset_init(const kb_cfg_hal_t *h)
{
    static uint8_t a[BODY], b[BODY];         /* BODY >= BODY_V1: a version 1 record is spread out in place */
    uint32_t sa = 0, sb = 0;
    int va, vb;
    hal = h;
    va = load(1, a, &sa);
    vb = load(2, b, &sb);
    if (va && (!vb || (int32_t)(sa - sb) > 0)) {
        memcpy(body, a, BODY); seq = sa; source = 1;
    } else if (vb) {
        memcpy(body, b, BODY); seq = sb; source = 2;
    } else {
        memset(body, 0, BODY); seq = 0; source = 0;
    }
    for (int k = 0; k < RGB_SCENES; k++) {
        rgb_scene_t *sc = (rgb_scene_t *)(void *)(body + PBODY + k * sizeof(rgb_scene_t));
        if (rgb_scene_check(sc) >= 0) memset(sc, 0, sizeof *sc);
    }
    scene_ver++;
}

const rgb_scene_t *rgb_scene_get(int idx)
{
    if (idx < 0 || idx >= RGB_SCENES) return 0;
    return (const rgb_scene_t *)(const void *)(body + PBODY + (uint32_t)idx * sizeof(rgb_scene_t));
}

uint32_t rgb_scene_version(void) { return scene_ver; }

static int save(void);

static int scene_apply(int k, uint32_t crc, int save_it, uint8_t *bad)
{
    uint8_t old[sizeof(rgb_scene_t)];
    int b, st = KB_CFG_OK;
    uint8_t *dst;
    *bad = 0xFF;
    if (k < 0 || k >= RGB_SCENES || stage_scene != k) return KB_CFG_ERR_RANGE;
    if (kb_cfg_crc32(0, stage, sizeof stage) != crc) return KB_CFG_ERR_CRC;
    b = rgb_scene_check((const rgb_scene_t *)(const void *)stage);
    if (b >= 0) { *bad = (uint8_t)b; return KB_CFG_ERR_INVALID; }
    dst = body + PBODY + (uint32_t)k * sizeof(rgb_scene_t);
    memcpy(old, dst, sizeof old);
    memcpy(dst, stage, sizeof stage);
    scene_ver++;
    if (save_it) {
        st = save();
        if (st != KB_CFG_OK) { memcpy(dst, old, sizeof old); scene_ver++; }
    }
    return st;
}

int rgb_preset_source(void) { return source; }

static int save(void)
{
    static uint8_t rec[HDR + BODY];
    uint8_t back[64];
    int s = source == 1 ? 2 : 1;
    uint32_t a = sector(s), nseq = seq + 1;
    put32(rec, RGB_PRESET_MAGIC);
    put16(rec + 4, 5);
    put16(rec + 6, BODY);
    put32(rec + 8, nseq);
    memcpy(rec + HDR, body, BODY);
    put32(rec + 12, kb_cfg_crc32(0, body, BODY));
    if (hal->erase_sector(a) != 0) return KB_CFG_ERR_FLASH;
    for (uint32_t off = 0; off < sizeof rec; off += 256) {
        uint32_t n = sizeof rec - off < 256 ? sizeof rec - off : 256;
        if (hal->program(a + off, rec + off, n) != 0) return KB_CFG_ERR_FLASH;
    }
    for (uint32_t off = 0; off < sizeof rec; off += sizeof back) {
        uint32_t n = sizeof rec - off < sizeof back ? sizeof rec - off : sizeof back;
        hal->read(a + off, back, n);
        if (memcmp(back, rec + off, n) != 0) return KB_CFG_ERR_FLASH;
    }
    seq = nseq;
    source = s;
    return KB_CFG_OK;
}

int rgb_preset_get(int slot, uint8_t out[RGB_PRESET_SIZE])
{
    if (slot < 0 || slot >= RGB_PRESETS) return KB_CFG_ERR_RANGE;
    memcpy(out, body + slot * RGB_PRESET_SIZE, RGB_PRESET_SIZE);
    return KB_CFG_OK;
}

/* the look on top of the defaults must be a valid kb_rgb_t */
static int valid(const uint8_t *p)
{
    kb_rgb_t r;
    kb_rgb2_t r2;
    if (p[0] > 1) return 0;
    if (!p[0]) return 1;
    if (p[RGB_PRESET_SCENE] >= RGB_SCENES && p[RGB_PRESET_SCENE] != RGB_PRESET_KEEP) return 0;
    rgb_defaults(&r);
    look_to(p + 1 + RGB_PRESET_NAME, &r);
    rgb2_defaults(&r2, &r);
    memcpy(&r2.range, p + L2, RGB_PRESET_LOOK2);
    return rgb_check(&r) < 0 && rgb2_check(&r2) < 0;
}

int rgb_preset_put(int slot, const uint8_t in[RGB_PRESET_SIZE])
{
    uint8_t old[RGB_PRESET_SIZE];
    int st;
    if (slot < 0 || slot >= RGB_PRESETS) return KB_CFG_ERR_RANGE;
    if (!valid(in)) return KB_CFG_ERR_INVALID;
    memcpy(old, body + slot * RGB_PRESET_SIZE, RGB_PRESET_SIZE);
    if (!in[0]) memset(body + slot * RGB_PRESET_SIZE, 0, RGB_PRESET_SIZE);   /* deleted: nothing left behind */
    else memcpy(body + slot * RGB_PRESET_SIZE, in, RGB_PRESET_SIZE);
    st = save();
    if (st != KB_CFG_OK) memcpy(body + slot * RGB_PRESET_SIZE, old, RGB_PRESET_SIZE);   /* flash keeps the old one */
    return st;
}

int rgb_preset_apply(int slot, kb_rgb_t *r, kb_rgb2_t *r2)
{
    const uint8_t *p;
    if (slot < 0 || slot >= RGB_PRESETS) return 0;
    p = body + slot * RGB_PRESET_SIZE;
    if (!p[0]) return 0;
    look_to(p + 1 + RGB_PRESET_NAME, r);
    memcpy(&r2->range, p + L2, RGB_PRESET_LOOK2);
    if (p[RGB_PRESET_SCENE] < RGB_SCENES) r2->scene = p[RGB_PRESET_SCENE];
    return 1;
}

int rgb_preset_name(int slot, char out[RGB_PRESET_NAME + 1])
{
    if (slot < 0 || slot >= RGB_PRESETS || !body[slot * RGB_PRESET_SIZE]) return 0;
    memcpy(out, body + slot * RGB_PRESET_SIZE + 1, RGB_PRESET_NAME);
    out[RGB_PRESET_NAME] = 0;
    return 1;
}

int rgb_preset_step(int cur, int dir)
{
    for (int n = 1; n <= RGB_PRESETS; n++) {
        int s = ((cur < 0 ? (dir > 0 ? -1 : 0) : cur) + dir * n + 2 * RGB_PRESETS) % RGB_PRESETS;
        if (body[s * RGB_PRESET_SIZE]) return s;
    }
    return -1;
}

int rgb_preset_handle_report(const uint8_t *rep, uint32_t len)
{
    uint8_t out[64] = {5, 0, 0, 0};
    uint32_t n;                               /* payload length: the report's own length byte, within the transfer */
    if (len < 4 || rep[0] != 5 || rep[1] < 0x28 || rep[1] > 0x2C) return 0;
    if (rep[1] >= 0x2A) {                     /* scenes */
        const uint8_t *p = rep + 4;
        uint32_t k, off, cnt;
        n = rep[2] < len - 4 ? rep[2] : len - 4;
        out[1] = rep[1];
        k = n >= 1 ? p[0] : 0xFFu;
        out[5] = (uint8_t)k;
        if (rep[1] == 0x2C) {
            uint8_t bad = 0xFF;
            out[4] = n >= 6 ? (uint8_t)scene_apply((int)k, get32(p + 1), p[5] & 1, &bad) : KB_CFG_ERR_RANGE;
            out[6] = bad;
            out[2] = 3;
        } else {
            off = n >= 3 ? p[1] : 0xFFu;
            cnt = n >= 3 ? p[2] : 0;
            out[6] = (uint8_t)off;
            out[4] = KB_CFG_ERR_RANGE;
            if (k < RGB_SCENES && cnt && cnt <= 56 && off + cnt <= sizeof(rgb_scene_t)) {
                if (rep[1] == 0x2A) {
                    memcpy(out + 8, body + PBODY + k * sizeof(rgb_scene_t) + off, cnt);
                    out[7] = (uint8_t)cnt;
                    out[4] = KB_CFG_OK;
                } else if (n >= 3 + cnt) {
                    if (stage_scene != (int)k) {      /* a new scene: start from its current bytes */
                        memcpy(stage, body + PBODY + k * sizeof(rgb_scene_t), sizeof stage);
                        stage_scene = (int)k;
                    }
                    memcpy(stage + off, p + 3, cnt);
                    out[4] = KB_CFG_OK;
                }
            }
            out[2] = rep[1] == 0x2A && out[4] == KB_CFG_OK ? (uint8_t)(4 + cnt) : 3;
        }
        hal->send_report(out);
        return 1;
    }
    n = rep[2] < len - 4 ? rep[2] : len - 4;
    out[1] = rep[1];
    out[5] = n >= 1 ? rep[4] : 0xFF;
    if (rep[1] == 0x28) {
        out[4] = n >= 1 ? (uint8_t)rgb_preset_get(rep[4], out + 6) : KB_CFG_ERR_RANGE;
        out[2] = out[4] ? 2 : 2 + RGB_PRESET_SIZE;
    } else {
        uint8_t in[RGB_PRESET_SIZE];
        out[4] = KB_CFG_ERR_RANGE;
        if (n >= 1 + RGB_PRESET_SIZE) {
            out[4] = (uint8_t)rgb_preset_put(rep[4], rep + 5);
        } else if (n == 1 + RGB_PRESET_V3_SIZE) {         /* a protocol 8 / 9 page: no scene byte */
            memcpy(in, rep + 5, RGB_PRESET_V3_SIZE);
            in[RGB_PRESET_SCENE] = in[0] ? RGB_PRESET_KEEP : 0;
            out[4] = (uint8_t)rgb_preset_put(rep[4], in);
        }
        out[2] = 2;
    }
    hal->send_report(out);
    return 1;
}
