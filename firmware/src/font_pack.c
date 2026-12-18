/* font_pack.c - see font_pack.h */
#include <string.h>
#include "font_pack.h"
#include "lcd_font.h"

static const kb_cfg_hal_t *g_hal;
static const uint8_t *g_xips[FONT_PACK_XIP_MAX], *g_xip, *g_data;
static int g_nxip, g_used = -1;
static void (*g_changed)(void);

const uint8_t *lcd_font_data(void) { return g_data; }
int font_pack_ok(void) { return g_data != 0; }
void font_pack_on_change(void (*cb)(void)) { g_changed = cb; }

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get24(const uint8_t *p) { return get16(p) | (uint32_t)p[2] << 16; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint32_t crc_upd(uint32_t crc, const uint8_t *p, uint32_t n)     /* zlib CRC-32, 4 bits at a time */
{
    static const uint32_t t[16] = {0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u,
                                   0x4DB26158u, 0x5005713Cu, 0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
                                   0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ t[crc & 15u];
        crc = (crc >> 4) ^ t[crc & 15u];
    }
    return ~crc;
}

static void set_data(const uint8_t *d)
{
    if (d == g_data) return;
    g_data = d;
    if (g_changed) g_changed();
}

/* the header as stored: 1 if it describes this build's pack */
static int header_ok(const uint8_t h[FONT_PACK_HDR])
{
    return get32(h) == FONT_PACK_MAGIC && get16(h + 4) == 1 && get32(h + 8) == lcd_font_pack_len &&
           get32(h + 12) == lcd_font_pack_crc && lcd_font_pack_len <= FONT_PACK_SIZE - FONT_PACK_HDR;
}

static int check_at(void)
{
    uint8_t h[FONT_PACK_HDR], direct[64];
    const uint8_t *d;
    uint32_t n;
    if (!g_hal || !g_xip) return 0;
    g_hal->read(FONT_PACK_BASE, h, sizeof h);
    if (!header_ok(h) || memcmp(g_xip, h, sizeof h) != 0) return 0;     /* the memory map shows the same flash */
    d = g_xip + FONT_PACK_HDR;
    n = lcd_font_pack_len < sizeof direct ? lcd_font_pack_len : sizeof direct;
    g_hal->read(FONT_PACK_BASE + FONT_PACK_HDR, direct, n);
    if (memcmp(d, direct, n) != 0) return 0;
    return crc_upd(0, d, lcd_font_pack_len) == lcd_font_pack_crc;
}

static int check(void)                          /* each candidate mapping in turn */
{
    for (int i = 0; i < g_nxip; i++) {
        g_xip = g_xips[i];
        if (check_at()) { g_used = i; return 1; }
    }
    g_xip = 0;
    g_used = -1;
    return 0;
}

int font_pack_init(const kb_cfg_hal_t *hal, const uint8_t *const *xip, int n)
{
    g_hal = hal;
    g_nxip = 0;
    for (int i = 0; i < n && i < FONT_PACK_XIP_MAX; i++) if (xip[i]) g_xips[g_nxip++] = xip[i];
    g_data = 0;
    set_data(check() ? g_xip + FONT_PACK_HDR : 0);
    return g_data != 0;
}

static void reply(uint8_t cmd, const uint8_t *p, uint8_t n)
{
    uint8_t rep[64];
    memset(rep, 0, sizeof rep);
    rep[0] = 5; rep[1] = cmd; rep[2] = n;
    memcpy(rep + 4, p, n);
    if (g_hal && g_hal->send_report) g_hal->send_report(rep);
}

int font_pack_handle_report(const uint8_t *rep, uint32_t len)
{
    uint8_t out[24];
    const uint8_t *p;
    uint32_t n;
    if (len < 4 || rep[0] != 5 || rep[1] < 0x3A || rep[1] > 0x3D) return 0;
    p = rep + 4;
    n = rep[2] < len - 4 ? rep[2] : len - 4;
    memset(out, 0, sizeof out);
    if (!g_hal) {
        out[0] = KB_CFG_ERR_RANGE;
        reply(rep[1], out, 1);
        return 1;
    }
    switch (rep[1]) {
    case 0x3A: {
        uint8_t h[FONT_PACK_HDR];
        g_hal->read(FONT_PACK_BASE, h, sizeof h);
        out[1] = (uint8_t)(g_data != 0);
        put32(out + 2, lcd_font_pack_len);
        put32(out + 6, lcd_font_pack_crc);
        put32(out + 10, get32(h) == FONT_PACK_MAGIC ? get32(h + 8) : 0);
        put32(out + 14, get32(h) == FONT_PACK_MAGIC ? get32(h + 12) : 0);
        out[18] = (uint8_t)(g_used < 0 ? 0xFF : g_used);
        reply(rep[1], out, 19);
        break;
    }
    case 0x3B: {
        uint32_t sec = n >= 1 ? p[0] : 0xFFu;
        out[1] = (uint8_t)sec;
        if (sec >= FONT_PACK_SIZE / 0x1000u) out[0] = KB_CFG_ERR_RANGE;
        else {
            set_data(0);                         /* nothing reads the pack while it changes */
            if (g_hal->erase_sector(FONT_PACK_BASE + sec * 0x1000u) != 0) out[0] = KB_CFG_ERR_FLASH;
        }
        reply(rep[1], out, 2);
        break;
    }
    case 0x3C: {
        uint32_t off = n >= 4 ? get24(p) : 0xFFFFFFu, c = n >= 4 ? p[3] : 0;
        if (n < 4 || !c || c > 56u || n < 4 + c || off >= FONT_PACK_SIZE || c > FONT_PACK_SIZE - off ||
            (off & 0xFFu) + c > 0x100u) out[0] = KB_CFG_ERR_RANGE;
        else {
            set_data(0);
            if (g_hal->program(FONT_PACK_BASE + off, p + 4, c) != 0) out[0] = KB_CFG_ERR_FLASH;
        }
        reply(rep[1], out, 1);
        break;
    }
    case 0x3D:
        set_data(check() ? g_xip + FONT_PACK_HDR : 0);
        out[1] = (uint8_t)(g_data != 0);
        reply(rep[1], out, 2);
        break;
    }
    return 1;
}
