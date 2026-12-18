/* lcd_anim.c - see lcd_anim.h */
#include <string.h>
#include "lcd_anim.h"

#define WAIT_POLLS 4000u                /* status reads while waiting for a page program (~10 ms on the keyboard) */

static lcd_stock_t *g_st;
static lcd_stock_t g_base;              /* stock's own counts / delay, from before any header */
static void (*g_send)(const uint8_t rep[64]);
static int g_held;
static uint32_t g_last, g_total, g_done, g_errors, g_lastblk;

static uint32_t crc32_upd(uint32_t crc, const uint8_t *p, uint32_t n)   /* zlib CRC-32, 4 bits at a time */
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

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get24(const uint8_t *p) { return get16(p) | (uint32_t)p[2] << 16; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

static int delay_ok(uint32_t d) { return d >= LCD_DELAY_MIN && d <= LCD_DELAY_MAX; }

static int rec_valid(const uint8_t *r, uint32_t magic)
{
    uint32_t n1 = r[5], n2 = r[6];
    if (get32(r) != magic || r[4] != 1 || crc32_upd(0, r, 12) != get32(r + 12)) return 0;
    if (n1 == 0xFF) return 1;
    if (magic == LCD_BOOT_MAGIC) return n1 >= 1 && n1 <= LCD_BOOT_FRAMES && delay_ok(get16(r + 8));
    return n1 + n2 <= LCD_ANIM_MAX && delay_ok(get16(r + 8)) && delay_ok(get16(r + 10));
}

static const uint8_t *last_rec(const uint8_t *area, uint32_t len, uint32_t magic)
{
    const uint8_t *last = 0;
    for (uint32_t off = 0; off + LCD_ANIM_REC <= len; off += LCD_ANIM_REC) {
        if (rec_valid(area + off, magic)) last = area + off;
    }
    return last;
}

int lcd_anim_parse_boot(const uint8_t *area, uint32_t len, lcd_stock_t *st)
{
    const uint8_t *r = last_rec(area, len, LCD_BOOT_MAGIC);
    if (!r || r[5] == 0xFF) return 0;
    st->boot_n = r[5];
    st->boot_delay_ms = (uint16_t)get16(r + 8);
    return 1;
}

int lcd_anim_parse(const uint8_t *area, uint32_t len, lcd_stock_t *st)
{
    const uint8_t *last = last_rec(area, len, LCD_ANIM_MAGIC);
    if (!last || last[5] == 0xFF) return 0;
    st->n1 = last[5];
    st->n2 = last[6];
    st->delay_ms = (uint16_t)get16(last + 8);
    st->delay2_ms = (uint16_t)get16(last + 10);
    return 1;
}

int lcd_anim_load(lcd_stock_t *st)
{
    static uint8_t area[LCD_ANIM_HDR_LEN];
    int r = 0;
    if (lcd_bus_flash_read(LCD_BOOT_HDR, area, sizeof area) == 0) r |= lcd_anim_parse_boot(area, sizeof area, st);
    if (lcd_bus_flash_read(LCD_ANIM_HDR, area, sizeof area) == 0) r |= lcd_anim_parse(area, sizeof area, st);
    return r;
}

void lcd_anim_init(lcd_stock_t *stock, void (*send)(const uint8_t rep[64]))
{
    g_st = stock;
    g_base = *stock;
    g_send = send;
    g_held = 0;
}

int lcd_anim_installing(void) { return g_held; }

int lcd_anim_progress(uint32_t *done, uint32_t *total)
{
    if (!g_held || !g_total) return 0;
    *done = g_done;
    *total = g_total;
    return 1;
}

/* the chip is idle (bounded wait); 0 = still busy / no bus */
static int ready(uint32_t polls)
{
    for (uint32_t i = 0; i <= polls; i++) {
        int sr = lcd_bus_flash_status();
        if (sr < 0) return 0;
        if (!(sr & 1)) return 1;
    }
    return 0;
}

static void release(void)
{
    lcd_stock_t st = g_base;
    (void)lcd_anim_load(&st);            /* what is on the flash now (no record: stock's own) */
    *g_st = st;
    lcd_set_stock(g_st);
    lcd_hold(0);
    g_held = 0;
}

static int write_header(const uint8_t *p, int boot)
{
    static uint8_t area[LCD_ANIM_HDR_LEN];
    const uint32_t hdr = boot ? LCD_BOOT_HDR : LCD_ANIM_HDR;
    uint8_t r[LCD_ANIM_REC];
    uint32_t off;
    memset(r, 0, sizeof r);
    put32(r, boot ? LCD_BOOT_MAGIC : LCD_ANIM_MAGIC);
    r[4] = 1;
    r[5] = p[0];
    r[6] = p[0] == 0xFF || boot ? 0 : p[1];
    put16(r + 8, get16(p + 2));
    put16(r + 10, boot ? 0 : get16(p + 4));
    if (p[0] == 0xFF) { put16(r + 8, 0); put16(r + 10, 0); }
    put32(r + 12, crc32_upd(0, r, 12));
    if (!ready(WAIT_POLLS) || lcd_bus_flash_read(hdr, area, sizeof area) != 0) return LA_BUSY;
    for (off = 0; off + LCD_ANIM_REC <= sizeof area; off += LCD_ANIM_REC) {
        uint32_t k = 0;
        while (k < LCD_ANIM_REC && area[off + k] == 0xFF) k++;
        if (k == LCD_ANIM_REC) break;
    }
    if (off + LCD_ANIM_REC > sizeof area) return LA_FULL;
    if (lcd_bus_flash_program(hdr + off, r, sizeof r) != 0 || !ready(WAIT_POLLS)) return LA_FLASH;
    if (lcd_bus_flash_read(hdr + off, area, sizeof r) != 0 || memcmp(area, r, sizeof r) != 0) return LA_FLASH;
    return LA_OK;
}

int lcd_anim_handle_report(const uint8_t *rep, uint32_t len, uint32_t now_ms)
{
    uint8_t out[64];
    const uint8_t *p;
    uint32_t n;
    if (len < 4 || rep[0] != 5 || rep[1] < 0x32 || rep[1] > LCD_ANIM_INFO) return 0;
    p = rep + 4;
    n = rep[2] < len - 4 ? rep[2] : len - 4;     /* payload: the report's own length byte, within the transfer */
    if (rep[1] == LCD_ANIM_WRITE_NR) {           /* streamed write: no reply, a refusal is counted */
        uint32_t a = n >= 4 ? get24(p) : 0, c = n >= 4 ? p[3] : 0;
        g_last = now_ms;
        if (!g_st || !g_held || n < 4 || !c || c > LCD_ANIM_CHUNK || n < 4 + c || a < LCD_WRITE_BASE ||
            a >= LCD_FLASH_SIZE || c > LCD_FLASH_SIZE - a || (a & (LCD_FLASH_PAGE - 1u)) + c > LCD_FLASH_PAGE ||
            !lcd_flash_held() || !ready(WAIT_POLLS) || lcd_bus_flash_program(a, p + 4, c) != 0) {
            if (g_errors < 255u) g_errors++;
        }
        return 1;
    }
    memset(out, 0, sizeof out);
    out[0] = 5;
    out[1] = rep[1];
    out[2] = 1;
    out[4] = LA_OK;
    g_last = now_ms;
    if (!g_st || !lcd_active()) {
        out[4] = LA_NO_SCREEN;
    } else if (rep[1] != 0x32 && rep[1] != 0x35 && rep[1] != 0x36 && rep[1] != LCD_ANIM_INFO && !g_held) {
        out[4] = LA_NOT_BEGUN;
    } else {
        switch (rep[1]) {
        case 0x32:
            g_held = 1;
            g_total = n >= 1 && p[0] <= LCD_ANIM_MAX ? p[0] : 0;
            g_done = 0;
            g_lastblk = 0;
            g_errors = 0;
            lcd_hold(1);
            out[5] = LCD_ANIM_MAX; out[6] = g_st->n1; out[7] = g_st->n2;
            put16(out + 8, g_st->delay_ms);
            put16(out + 10, g_st->delay2_ms ? g_st->delay2_ms : g_st->delay_ms);
            out[2] = 8;
            break;
        case 0x33: {
            uint32_t b = n >= 1 ? p[0] : 0;
            out[5] = (uint8_t)b;
            out[2] = 2;
            if (n < 1 || b < LCD_BOOT_BLOCK || b >= LCD_ANIM_BLOCK + LCD_ANIM_MAX) out[4] = LA_RANGE;
            else if (!lcd_flash_held() || !ready(WAIT_POLLS)) out[4] = LA_BUSY;
            else if (lcd_bus_flash_erase_block(b * LCD_BLOCK) != 0) out[4] = LA_FLASH;
            else if (b != g_lastblk) {                 /* the next frame (a second try erases the same block) */
                g_lastblk = b;
                if (g_done < g_total) g_done++;
            }
            break;
        }
        case 0x34: {
            uint32_t a = n >= 4 ? get24(p) : 0, c = n >= 4 ? p[3] : 0;
            if (n < 4 || !c || c > LCD_ANIM_CHUNK || n < 4 + c || a < LCD_WRITE_BASE || a >= LCD_FLASH_SIZE ||
                c > LCD_FLASH_SIZE - a || (a & (LCD_FLASH_PAGE - 1u)) + c > LCD_FLASH_PAGE) out[4] = LA_RANGE;
            else if (!lcd_flash_held() || !ready(WAIT_POLLS)) out[4] = LA_BUSY;
            else if (lcd_bus_flash_program(a, p + 4, c) != 0) out[4] = LA_FLASH;
            break;
        }
        case 0x35: {
            int sr = lcd_bus_flash_status();
            out[5] = (uint8_t)(sr < 0 || (sr & 1));
            out[6] = (uint8_t)g_held;
            out[7] = (uint8_t)g_errors;
            out[2] = 4;
            break;
        }
        case 0x36: {
            static uint8_t buf[256];
            uint32_t a = n >= 6 ? get24(p) : 0, l = n >= 6 ? get24(p + 3) : 0, crc = 0;
            out[2] = 5;
            if (n < 6 || !l || l > LCD_BLOCK || a >= LCD_FLASH_SIZE || l > LCD_FLASH_SIZE - a) { out[4] = LA_RANGE; break; }
            if (g_held && !lcd_flash_held()) { out[4] = LA_BUSY; break; }
            if (!ready(WAIT_POLLS)) { out[4] = LA_BUSY; break; }
            for (uint32_t off = 0; off < l; off += sizeof buf) {
                uint32_t k = l - off < sizeof buf ? l - off : sizeof buf;
                if (lcd_bus_flash_read(a + off, buf, k) != 0) { out[4] = LA_FLASH; break; }
                crc = crc32_upd(crc, buf, k);
            }
            put32(out + 5, crc);
            break;
        }
        case LCD_ANIM_INFO: {
            const lcd_stock_t *st = g_st;
            uint32_t d1 = st->delay_ms, d2 = st->delay2_ms ? st->delay2_ms : st->delay_ms;
            out[5] = st->n1; out[6] = st->n2;
            put16(out + 7, d1); put16(out + 9, d2);
            out[11] = st->boot_n ? st->boot_n : LCD_BOOT_FRAMES;
            put16(out + 12, st->boot_delay_ms ? st->boot_delay_ms : d1);
            out[2] = 10;
            break;
        }
        case 0x37: {
            uint32_t n1 = n >= 7 ? p[0] : 0, n2 = n >= 7 ? p[1] : 0;
            const int boot = n >= 7 && (p[6] & 2);
            out[2] = 3;
            if (n < 7) { out[4] = LA_RANGE; break; }
            if (boot ? (n1 != 0xFF && (n1 < 1 || n1 > LCD_BOOT_FRAMES || !delay_ok(get16(p + 2))))
                     : (n1 != 0xFF && (n1 + n2 > LCD_ANIM_MAX || !delay_ok(get16(p + 2)) || !delay_ok(get16(p + 4))))) {
                out[4] = LA_INVALID;
                break;
            }
            if (p[6] & 1) out[4] = (uint8_t)write_header(p, boot);
            if (out[4] == LA_OK) {
                if (!ready(WAIT_POLLS)) { out[4] = LA_BUSY; break; }
                release();
                if (boot) lcd_play_boot();            /* show what was installed */
            }
            out[5] = boot ? (g_st->boot_n ? g_st->boot_n : LCD_BOOT_FRAMES) : g_st->n1;
            out[6] = boot ? 0 : g_st->n2;
            break;
        }
        }
    }
    if (g_send) g_send(out);
    return 1;
}

void lcd_anim_poll(uint32_t now_ms)
{
    if (g_held && now_ms - g_last >= LCD_ANIM_IDLE_MS && ready(0)) release();
}
