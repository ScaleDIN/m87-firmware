/* kb_cfg.c - settings storage (A/B sectors) and the USB settings protocol. See kb_cfg.h. */
#include <string.h>
#include "kb_cfg.h"
#include "rgb_core.h"

typedef char size_check[(sizeof(kb_settings_t) == KB_CFG_SIZE) ? 1 : -1];

static const kb_cfg_hal_t *hal;
static kb_settings_t live, staging;
static int source, unsaved, keyboard_mode;   /* source: 0 defaults, 1 A, 2 B */
static uint32_t seq;
static uint32_t reset_since;
static int reset_armed, reset_done;
static int page_dirty;
static uint32_t page_since;

uint32_t kb_cfg_crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

static uint32_t sector_addr(int slot) { return KB_CFG_BASE + (uint32_t)(slot - 1) * KB_CFG_SECTOR; }

/* 1 if the slot holds a valid record; fills *s and *sq */
static int load_slot(int slot, kb_settings_t *s, uint32_t *sq)
{
    uint8_t h[KB_CFG_HDR];
    uint32_t a = sector_addr(slot);
    uint32_t ver, len;
    hal->read(a, h, KB_CFG_HDR);
    ver = get16(h + 4);
    len = get16(h + 6);
    if (get32(h) != KB_CFG_MAGIC || !((ver == KB_CFG_VERSION && len == KB_CFG_SIZE) ||
                                      (ver == 2 && len == KB_CFG_V2_SIZE) || (ver == 1 && len == KB_CFG_V1_SIZE))) {
        return 0;
    }
    memset(s, 0, sizeof *s);              /* older records are shorter: the rest starts as zeros (= fill in) */
    hal->read(a + KB_CFG_HDR, (uint8_t *)s, len);
    if (kb_cfg_crc32(0, (const uint8_t *)s, len) != get32(h + 12)) return 0;
    if (ver == 1) {                       /* v0.4-v0.6 record: add the screen, move the animation pages */
        lcd_screen_defaults(&s->screen);
        if (s->lcd_page == 1 || s->lcd_page == 2) s->lcd_page = (uint8_t)(s->lcd_page + 3);
    }
    kb_settings_fixup(s);                 /* before v0.8: RGB defaults */
    if (kb_settings_check(s) >= 0) return 0;
    *sq = get32(h + 8);
    return 1;
}

void kb_cfg_init(const kb_cfg_hal_t *h, int keyboard)
{
    kb_settings_t a, b;
    uint32_t sa = 0, sb = 0;
    hal = h;
    keyboard_mode = keyboard;
    int va = load_slot(1, &a, &sa), vb = load_slot(2, &b, &sb);
    if (va && (!vb || (int32_t)(sa - sb) > 0)) {
        live = a; seq = sa; source = 1;
    } else if (vb) {
        live = b; seq = sb; source = 2;
    } else {
        kb_settings_defaults(&live); seq = 0; source = 0;
    }
    staging = live;
    unsaved = 0;
    reset_armed = reset_done = 0;
    page_dirty = 0;
}

const kb_settings_t *kb_cfg_live(void) { return &live; }
int kb_cfg_source(void) { return source; }
int kb_cfg_save_pending(void) { return page_dirty; }
uint32_t kb_cfg_seq(void) { return seq; }

/* Write live to the other sector. Never touches the sector holding the current record. */
static int save(void)
{
    static uint8_t rec[KB_CFG_HDR + KB_CFG_SIZE];
    uint8_t back[64];
    int slot = source == 1 ? 2 : 1;
    uint32_t a = sector_addr(slot), nseq = seq + 1;
    put32(rec, KB_CFG_MAGIC);
    put16(rec + 4, KB_CFG_VERSION);
    put16(rec + 6, KB_CFG_SIZE);
    put32(rec + 8, nseq);
    memcpy(rec + KB_CFG_HDR, &live, KB_CFG_SIZE);
    put32(rec + 12, kb_cfg_crc32(0, rec + KB_CFG_HDR, KB_CFG_SIZE));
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
    source = slot;
    unsaved = 0;
    page_dirty = 0;
    return KB_CFG_OK;
}

int kb_cfg_reset(int save_it)
{
    kb_settings_defaults(&live);
    staging = live;
    unsaved = 1;
    return save_it ? save() : KB_CFG_OK;
}

void kb_cfg_set_lcd_page(uint8_t page, uint32_t now_ms)
{
    if (page > KB_LCD_PAGE_ANIM2 || page == live.lcd_page) return;
    live.lcd_page = page;
    staging.lcd_page = page;
    unsaved = 1;
    page_dirty = 1;
    page_since = now_ms;
}

void kb_cfg_set_rgb(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t now_ms)
{
    if (rgb_check(r) >= 0 || (r2 && rgb2_check(r2) >= 0)) return;
    if (memcmp(r, &live.rgb, sizeof *r) == 0 && (!r2 || memcmp(r2, &live.rgb2, sizeof *r2) == 0)) return;
    live.rgb = *r;
    staging.rgb = *r;
    if (r2) {
        live.rgb2 = *r2;
        staging.rgb2 = *r2;
    }
    unsaved = 1;
    page_dirty = 1;                       /* same quiet-time save as the LCD page */
    page_since = now_ms;
}

void kb_cfg_set_kb_flags(uint8_t flags, uint32_t now_ms)
{
    if (flags & ~(KB_FLAG_6KRO | KB_FLAG_MAC) || flags == live.kb_flags) return;
    live.kb_flags = flags;
    staging.kb_flags = flags;
    unsaved = 1;
    page_dirty = 1;                       /* the same quiet-time save as the LCD page */
    page_since = now_ms;
}

void kb_cfg_set_lcd_dim(uint8_t dim, uint32_t now_ms)
{
    if (dim > LCD_DIM_MAX || dim == live.screen.dim) return;
    live.screen.dim = dim;
    staging.screen.dim = dim;
    unsaved = 1;
    page_dirty = 1;                       /* the same quiet-time save as the LCD page */
    page_since = now_ms;
}

int kb_cfg_set_key(int layer, int idx, uint16_t code, uint32_t now_ms)
{
    if (layer < 0 || layer >= KB_LAYERS || idx < 0 || idx >= KB_KEYS || !kb_code_known(code)) return -1;
    if (live.keymap[layer][idx] == code) return 0;
    live.keymap[layer][idx] = code;
    staging.keymap[layer][idx] = code;
    unsaved = 1;
    page_dirty = 1;                       /* the same quiet-time save as the LCD page */
    page_since = now_ms;
    return 0;
}

void kb_cfg_reset_keymap(uint32_t now_ms)
{
    if (memcmp(live.keymap, kb_default_keymap, sizeof live.keymap) == 0) return;
    memcpy(live.keymap, kb_default_keymap, sizeof live.keymap);
    memcpy(staging.keymap, kb_default_keymap, sizeof staging.keymap);
    unsaved = 1;
    page_dirty = 1;
    page_since = now_ms;
}

void kb_cfg_poll(uint32_t now_ms)
{
    if (page_dirty && now_ms - page_since >= KB_CFG_PAGE_SAVE_MS) {
        page_dirty = 0;                   /* one try; a failed save leaves the old record, still valid */
        (void)save();
    }
    if (!keyboard_mode || !kb_core_code_held(KB_CODE_RESET)) {
        reset_armed = reset_done = 0;
        return;
    }
    if (!reset_armed) {
        reset_armed = 1;
        reset_since = now_ms;
    } else if (!reset_done && now_ms - reset_since >= KB_CFG_RESET_MS) {
        reset_done = 1;                   /* once per hold */
        (void)kb_cfg_reset(1);
    }
}

static void reply(uint8_t cmd, const uint8_t *payload, uint8_t n)
{
    uint8_t rep[64] = {5, cmd, n, 0};
    memcpy(rep + 4, payload, n);
    hal->send_report(rep);
}

int kb_cfg_handle_report(const uint8_t *rep, uint32_t len)
{
    uint8_t out[60] = {0};
    if (len < 4 || rep[0] != 5 || rep[1] < 0x20 || rep[1] > 0x25) return 0;
    const uint8_t cmd = rep[1], *p = rep + 4;
    const uint32_t plen = len - 4;
    switch (cmd) {
    case 0x20:
        out[0] = KB_CFG_PROTO;
        out[1] = (uint8_t)keyboard_mode;
        put16(out + 2, KB_CFG_SIZE);
        out[4] = KB_KEYS;
        out[5] = KB_LAYERS;
        out[6] = KB_KNOB_MAX;
        out[7] = (uint8_t)source;
        put32(out + 8, seq);
        out[12] = (uint8_t)unsaved;
        reply(cmd, out, 13);
        break;
    case 0x21: {
        uint32_t off = plen >= 4 ? get16(p) : 0xFFFF, n = plen >= 4 ? p[2] : 0;
        static kb_settings_t def;
        const uint8_t *src = (const uint8_t *)&live;
        if (plen >= 4 && p[3] == 1) {
            kb_settings_defaults(&def);
            src = (const uint8_t *)&def;
        }
        put16(out + 1, off);
        if (n == 0 || n > KB_CFG_CHUNK || off + n > KB_CFG_SIZE) {
            out[0] = KB_CFG_ERR_RANGE;
            reply(cmd, out, 4);
        } else {
            out[3] = (uint8_t)n;
            memcpy(out + 4, src + off, n);
            reply(cmd, out, (uint8_t)(4 + n));
        }
        break;
    }
    case 0x22: {
        uint32_t off = plen >= 3 ? get16(p) : 0xFFFF, n = plen >= 3 ? p[2] : 0;
        out[0] = KB_CFG_ERR_RANGE;
        if (n && n <= KB_CFG_CHUNK && off + n <= KB_CFG_SIZE && 3 + n <= plen) {
            memcpy((uint8_t *)&staging + off, p + 3, n);
            out[0] = KB_CFG_OK;
        }
        put16(out + 1, off);
        reply(cmd, out, 3);
        break;
    }
    case 0x23: {
        int bad = -1;
        out[0] = KB_CFG_ERR_RANGE;
        if (plen >= 5) {
            if (kb_cfg_crc32(0, (const uint8_t *)&staging, KB_CFG_SIZE) != get32(p)) {
                out[0] = KB_CFG_ERR_CRC;
            } else if (kb_settings_fixup(&staging), (bad = kb_settings_check(&staging)) >= 0) {
                out[0] = KB_CFG_ERR_INVALID;
            } else {
                live = staging;
                unsaved = 1;
                out[0] = (p[4] & 1) ? (uint8_t)save() : KB_CFG_OK;
            }
        }
        put32(out + 1, seq);
        put16(out + 5, bad < 0 ? 0xFFFF : (uint32_t)bad);
        reply(cmd, out, 7);
        break;
    }
    case 0x24:
        out[0] = (uint8_t)kb_cfg_reset(plen >= 1 && (p[0] & 1));
        put32(out + 1, seq);
        reply(cmd, out, 5);
        break;
    case 0x25:
        out[0] = keyboard_mode ? (uint8_t)kb_core_fn_active() : 0;
        if (keyboard_mode) kb_core_keys(out + 1);
        reply(cmd, out, 16);
        break;
    }
    return 1;
}
