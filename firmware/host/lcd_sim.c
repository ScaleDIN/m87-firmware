/* Host simulator for lcd_core (bus + screen): a fake HSPI with two chip-selects, an 8 MB SPI NOR flash model
 * and an ST7789 model. Built as lcd_sim.dll by build_sim.sh, driven from test_lcd.py.
 *
 * Recorded errors (tests assert all zero)
 *  - flash_bad:  the flash saw a command other than 03 / 9F / 90 (anything that could erase or program it),
 *                or a read running off the end of the chip
 *  - lcd_bad:    the LCD saw data with no command, a window outside the panel, more pixels than the window,
 *                3C without a preceding 2C, or a command not used by the stock init
 *  - order_bad:  pixel/window traffic before sleep-out + init, or the backlight on before a picture was drawn
 *  - collide:    anything touched the bus (select, D/C, a transfer) while a DMA transfer was still running,
 *                or a DMA buffer was not word-aligned
 * DMA model: xfer_start() only records the transfer; the data moves when it completes (0.7 us per byte at
 * 12 MHz), so a buffer changed while it runs shows up in the picture. busy() polls advance a spin clock, so
 * synchronous callers that wait for the bus terminate. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lcd_core.h"
#include "../src/lcd_anim.h"
#include "fontpack_host.h"
#include "../src/lcd_screen.h"
#include "../src/lcd_status.h"

/* status-page inputs: the model (leds come from sim_lcd_task) and the screen layouts */
static lcd_status_t model;
static lcd_screen_t screen;
static int screen_set;

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

static uint8_t *flash;                     /* LCD_FLASH_SIZE bytes */
static int dev = -1, dc_level = 1, reset_level, backlight;
static int flash_bad, lcd_bad, order_bad, flash_cmds, lcd_cmds, selects, collide, dma_n;
static uint32_t bytes_this_task, max_task_bytes, last_bad_cmd;
static uint8_t rems_id[2] = {0x5E, 0x16};
static uint32_t sim_now, t_sleep_out, t_first_cmd, t_after_sleep, reset_log[8], n_reset_log;
static int first_cmd_seen, after_sleep_seen;

/* ST7789 */
static uint8_t cur_cmd, have_cmd, madctl, colmod, slept_out, display_on, inverted;
static uint8_t param[16];
static uint32_t nparam;
static uint16_t cx0, cx1, ry0, ry1, px, py;
static int ram_open;                       /* a 2C started a memory write that 3C may continue */
static uint8_t fb[LCD_H][LCD_W][2];
static uint8_t pix_half, pix_hi;
static uint32_t pixels_in_write, window_pixels;
static uint32_t init_cmds;                 /* bit per stock init command seen */

static void lcd_cmd(uint8_t c)
{
    static const uint8_t ok[] = {0x11, 0x36, 0x3A, 0x21, 0xB2, 0xB7, 0xBB, 0xC0, 0xC2, 0xC3, 0xC4, 0xC6,
                                 0xD0, 0xD6, 0xE0, 0xE1, 0x29, 0x2A, 0x2B, 0x2C, 0x3C};
    int known = 0;
    for (unsigned i = 0; i < sizeof ok; i++) {
        if (ok[i] == c) {
            known = 1;
            if (i < 17) init_cmds |= 1u << i;
        }
    }
    if (!known) { lcd_bad++; last_bad_cmd = c; }
    if (!first_cmd_seen) { first_cmd_seen = 1; t_first_cmd = sim_now; }
    if (slept_out && !after_sleep_seen) { after_sleep_seen = 1; t_after_sleep = sim_now; }
    lcd_cmds++;
    cur_cmd = c;
    have_cmd = 1;
    nparam = 0;
    pix_half = 0;
    if (c == 0x11) { slept_out = 1; t_sleep_out = sim_now; }
    if (c == 0x29) display_on = 1;
    if (c == 0x21) inverted = 1;
    if (c == 0x2A || c == 0x2B) ram_open = 0;
    if (c == 0x2C || c == 0x3C) {
        if ((init_cmds & 0x1FFFFu) != 0x1FFFFu || !slept_out || !display_on) order_bad++;
        if (c == 0x2C) {
            px = cx0;
            py = ry0;
            pixels_in_write = 0;
            window_pixels = (uint32_t)(cx1 - cx0 + 1) * (uint32_t)(ry1 - ry0 + 1);
            ram_open = 1;
        } else if (!ram_open) {
            lcd_bad++;                     /* 3C with nothing to continue */
        }
    }
}

static void lcd_data(uint8_t b)
{
    if (!have_cmd) { lcd_bad++; return; }
    if (cur_cmd == 0x2C || cur_cmd == 0x3C) {
        if (!pix_half) { pix_hi = b; pix_half = 1; return; }
        pix_half = 0;
        if (++pixels_in_write > window_pixels) { lcd_bad++; return; }
        if (px < LCD_X_OFF || py < LCD_Y_OFF || px >= LCD_X_OFF + LCD_W || py >= LCD_Y_OFF + LCD_H) {
            lcd_bad++;
        } else {
            fb[py - LCD_Y_OFF][px - LCD_X_OFF][0] = pix_hi;
            fb[py - LCD_Y_OFF][px - LCD_X_OFF][1] = b;
        }
        if (++px > cx1) { px = cx0; py++; }
        return;
    }
    if (nparam < sizeof param) param[nparam] = b;
    nparam++;
    if (cur_cmd == 0x36 && nparam == 1) madctl = b;
    if (cur_cmd == 0x3A && nparam == 1) colmod = b;
    if ((cur_cmd == 0x2A || cur_cmd == 0x2B) && nparam == 4) {
        uint16_t a = (uint16_t)(param[0] << 8 | param[1]), e = (uint16_t)(param[2] << 8 | param[3]);
        if (a > e) lcd_bad++;
        if (cur_cmd == 0x2A) {
            cx0 = a; cx1 = e;
            if (a < LCD_X_OFF || e >= LCD_X_OFF + LCD_W) lcd_bad++;
        } else {
            ry0 = a; ry1 = e;
            if (a < LCD_Y_OFF || e >= LCD_Y_OFF + LCD_H) lcd_bad++;
        }
        if (!slept_out) order_bad++;
    }
}

/* ---------------------------------------------------------------- the fake port */
static void raw_xfer(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn);

static struct { int on, dev, dc; const uint8_t *wr; uint32_t wn; uint8_t *rd; uint32_t rn; uint64_t done; } dma;
static uint64_t now_us;

static void dma_complete_if_due(void)
{
    if (dma.on && now_us >= dma.done) {
        int save_dev = dev, save_dc = dc_level;
        dma.on = 0;
        dev = dma.dev; dc_level = dma.dc;
        raw_xfer(dma.wr, dma.wn, dma.rd, dma.rn);
        dev = save_dev; dc_level = save_dc;
    }
}

static void check_idle(void)
{
    dma_complete_if_due();
    if (dma.on) collide++;
}

static int p_busy(void)
{
    dma_complete_if_due();
    if (dma.on) now_us += 10;            /* a caller spinning on busy() lets time pass */
    return dma.on;
}

static void p_xfer_start(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn)
{
    check_idle();
    if (((uintptr_t)wr & 3) || ((uintptr_t)rd & 3)) collide++;
    dma.on = 1; dma.dev = dev; dma.dc = dc_level;
    dma.wr = wr; dma.wn = wn; dma.rd = rd; dma.rn = rn;
    dma.done = now_us + (uint64_t)(wn + rn) * 7 / 10 + 5;
    dma_n++;
}

static void p_select(int d)
{
    check_idle();
    if (d != LCD_DEV_FLASH && d != LCD_DEV_LCD) { flash_bad++; lcd_bad++; return; }
    if (d != dev) selects++;
    dev = d;
}

static void p_dc(int level) { check_idle(); dc_level = level ? 1 : 0; }

/* writing model (animations): WEL latch, busy for a number of status reads after an erase / program */
static int wel, busy_reads, write_bad, read_busy, erases, programs, erase_busy = 30;
static uint32_t last_erase;

static void flash_xfer(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn)
{
    flash_cmds++;
    if (wn == 0) { flash_bad++; return; }
    if (busy_reads && wr[0] != 0x05) { read_busy++; return; }   /* the chip ignores everything but 05 while busy */
    switch (wr[0]) {
    case 0x05:
        if (wn != 1 || rn != 1) flash_bad++;
        if (rd) rd[0] = (uint8_t)((busy_reads ? 1 : 0) | (wel ? 2 : 0));
        if (busy_reads) busy_reads--;
        return;
    case 0x06:
        if (wn != 1 || rn) flash_bad++;
        wel = 1;
        return;
    case 0xD8: {
        uint32_t a;
        if (wn != 4 || rn || !wel) { flash_bad++; wel = 0; return; }
        a = (uint32_t)wr[1] << 16 | (uint32_t)wr[2] << 8 | wr[3];
        wel = 0;
        if (a < 0x090000u || (a & 0xFFFFu)) { write_bad++; return; }       /* blocks 0-8: never */
        memset(flash + a, 0xFF, LCD_BLOCK);
        erases++; last_erase = a; busy_reads = erase_busy;
        return;
    }
    case 0x02: {
        uint32_t a, n = wn - 4;
        if (wn < 5 || rn || !wel) { flash_bad++; wel = 0; return; }
        a = (uint32_t)wr[1] << 16 | (uint32_t)wr[2] << 8 | wr[3];
        wel = 0;
        if (a < 0x090000u || (a & 255u) + n > 256u || (uint64_t)a + n > LCD_FLASH_SIZE) { write_bad++; return; }
        for (uint32_t i = 0; i < n; i++) flash[a + i] &= wr[4 + i];   /* NOR: programming only clears bits */
        programs++; busy_reads = 2;
        return;
    }
    case 0x03: {
        uint32_t a;
        if (wn != 4) { flash_bad++; return; }
        a = (uint32_t)wr[1] << 16 | (uint32_t)wr[2] << 8 | wr[3];
        if ((uint64_t)a + rn > LCD_FLASH_SIZE) { flash_bad++; return; }
        if (rd) memcpy(rd, flash + a, rn);
        return;
    }
    case 0x9F: {
        static const uint8_t id[3] = {0x5E, 0x40, 0x17};
        if (wn != 1 || rn > 3) flash_bad++;
        if (rd) memcpy(rd, id, rn > 3 ? 3 : rn);
        return;
    }
    case 0x90: {
        if (wn != 4 || rn > 2) flash_bad++;
        if (rd) memcpy(rd, rems_id, rn > 2 ? 2 : rn);
        return;
    }
    default:
        flash_bad++;                       /* C7 / 60 / 20 / 52 / 01 ... must never happen */
        last_bad_cmd = wr[0];
        return;
    }
}

static void p_xfer(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn)
{
    check_idle();
    bytes_this_task += wn + rn;          /* CPU-driven bytes: what one lcd_task call may block on */
    raw_xfer(wr, wn, rd, rn);
}

static void raw_xfer(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn)
{
    if (dev == LCD_DEV_FLASH) {
        flash_xfer(wr, wn, rd, rn);
    } else if (dev == LCD_DEV_LCD) {
        if (rn) lcd_bad++;                 /* we never read the LCD */
        for (uint32_t i = 0; i < wn; i++) {
            if (dc_level) lcd_data(wr[i]);
            else lcd_cmd(wr[i]);
        }
    } else {
        flash_bad++;
    }
}

static void p_reset(int level)
{
    if (n_reset_log < 8) reset_log[n_reset_log++] = (uint32_t)level << 31 | sim_now;
    reset_level = level;
}

static void p_backlight(int on)
{
    lcd_stats_t st;
    lcd_get_stats(&st);
    if (on && st.frames == 0) order_bad++;   /* never show uninitialised panel RAM */
    backlight = on;
}

static const lcd_port_t port = {p_select, p_dc, p_xfer, p_xfer_start, p_busy, p_reset, p_backlight};
static const lcd_port_t port_sync = {p_select, p_dc, p_xfer, 0, 0, p_reset, p_backlight};

/* ---------------------------------------------------------------- exports */
EXPORT void sim_lcd_flash_set(const uint8_t *img, uint32_t len)
{
    if (!flash) flash = (uint8_t *)malloc(LCD_FLASH_SIZE);
    memset(flash, 0xFF, LCD_FLASH_SIZE);
    memcpy(flash, img, len < LCD_FLASH_SIZE ? len : LCD_FLASH_SIZE);
}

EXPORT void sim_lcd_flash_poke(uint32_t addr, const uint8_t *p, uint32_t n)
{
    if (flash && addr < LCD_FLASH_SIZE && n <= LCD_FLASH_SIZE - addr) memcpy(flash + addr, p, n);
}

EXPORT void sim_lcd_reset_model(void)
{
    memset(&model, 0, sizeof model);
    screen_set = 0;
    dev = -1; dc_level = 1; reset_level = 0; backlight = 0;
    flash_bad = lcd_bad = order_bad = flash_cmds = lcd_cmds = selects = 0;
    max_task_bytes = 0; last_bad_cmd = 0;
    cur_cmd = have_cmd = madctl = colmod = slept_out = display_on = inverted = 0;
    ram_open = 0; init_cmds = 0;
    first_cmd_seen = after_sleep_seen = 0; n_reset_log = 0; sim_now = 0;
    collide = dma_n = 0; memset(&dma, 0, sizeof dma); now_us = 0;
    wel = busy_reads = write_bad = read_busy = erases = programs = 0; erase_busy = 30;
    memset(fb, 0, sizeof fb);
}

EXPORT int sim_lcd_init(int n1, int n2, int delay, int boot, int with_port, uint32_t now)
{
    lcd_stock_t st;
    st.n1 = (uint8_t)n1;
    st.n2 = (uint8_t)n2;
    st.delay_ms = (uint16_t)delay;
    st.delay2_ms = 0;
    st.boot_n = 0;
    st.boot_delay_ms = 0;
    lcd_bus_init(with_port == 2 ? &port_sync : with_port ? &port : 0);
    return lcd_init(&st, boot, now);
}


EXPORT void sim_lcd_set_screen(const uint8_t s[512]) { memcpy(&screen, s, sizeof screen); screen_set = 1; }
/* v: time_ok hour min sec wday day month year leds(ignored) wpm keys_today */
EXPORT void sim_lcd_set_status(const uint32_t v[11], const uint8_t hist[30])
{
    model.time_ok = (uint8_t)v[0]; model.hour = (uint8_t)v[1]; model.min = (uint8_t)v[2]; model.sec = (uint8_t)v[3];
    model.wday = (uint8_t)v[4]; model.day = (uint8_t)v[5]; model.month = (uint8_t)v[6]; model.year = (uint8_t)v[7];
    model.wpm = (uint16_t)v[9]; model.keys_today = v[10];
    memcpy(model.hist, hist, sizeof model.hist);
}

EXPORT void sim_lcd_task(uint32_t now, int page, int leds, int delay)
{
    lcd_inputs_t in;
    if (!screen_set) { lcd_screen_defaults(&screen); screen_set = 1; }
    model.leds = (uint8_t)leds;
    in.page = (uint8_t)page;
    in.delay_ms = (uint16_t)delay;
    in.status = &model;
    in.screen = &screen;
    bytes_this_task = 0;
    sim_now = now;
    if ((uint64_t)now * 1000 > now_us) now_us = (uint64_t)now * 1000;
    lcd_task(now, &in);
    if (bytes_this_task > max_task_bytes) max_task_bytes = bytes_this_task;
}

EXPORT void sim_lcd_fb(uint8_t *out) { memcpy(out, fb, sizeof fb); }

/* out[0..17]: flash_bad lcd_bad order_bad flash_cmds lcd_cmds selects max_task_bytes backlight
 *             frames renders shown_page booting madctl colmod reset_level last_bad_cmd collide dma_n */
EXPORT void sim_lcd_stats(int *out)
{
    out[16] = collide; out[17] = dma_n;
    lcd_stats_t s;
    lcd_get_stats(&s);
    out[0] = flash_bad; out[1] = lcd_bad; out[2] = order_bad; out[3] = flash_cmds;
    out[4] = lcd_cmds; out[5] = selects; out[6] = (int)max_task_bytes; out[7] = backlight;
    out[8] = (int)s.frames; out[9] = (int)s.renders; out[10] = s.shown_page; out[11] = s.booting;
    out[12] = madctl; out[13] = colmod; out[14] = reset_level; out[15] = (int)last_bad_cmd;
}

EXPORT int sim_lcd_active(void) { return lcd_active(); }

/* ---------------------------------------------------------------- font pack (font_pack.c) */
EXPORT int sim_font_load(const uint8_t *bin, uint32_t len, int xip_ok) { return fp_load(bin, len, xip_ok); }
EXPORT int sim_font_report(const uint8_t *rep, uint32_t len, uint8_t *out)
{
    int h;
    fp_sent = 0;
    h = font_pack_handle_report(rep, len);
    memcpy(out, fp_last_rep, 64);
    return h ? fp_sent : -1;
}
EXPORT void sim_font_stats(int *out) { out[0] = fp_violations; out[1] = fp_erases; out[2] = fp_programs; out[3] = font_pack_ok(); }
EXPORT void sim_font_area(uint8_t *out) { memcpy(out, fp_area, sizeof fp_area); }
EXPORT void sim_font_redraw_hook(void) { font_pack_on_change(lcd_redraw); }

/* ---------------------------------------------------------------- animations (lcd_anim) */
static lcd_stock_t anim_stock;
static uint8_t anim_rep[64];
static int anim_sent;
static void anim_send(const uint8_t rep[64]) { memcpy(anim_rep, rep, 64); anim_sent++; }

EXPORT void sim_anim_start(int n1, int n2, int delay)   /* as main.c lcd_start: stock's counts, then the header */
{
    anim_stock.n1 = (uint8_t)n1; anim_stock.n2 = (uint8_t)n2; anim_stock.delay_ms = (uint16_t)delay;
    anim_stock.delay2_ms = 0;
    anim_stock.boot_n = 0;
    anim_stock.boot_delay_ms = 0;
    lcd_anim_init(&anim_stock, anim_send);
    (void)lcd_anim_load(&anim_stock);
    wel = busy_reads = write_bad = read_busy = erases = programs = 0;
}
EXPORT int sim_anim_report(const uint8_t *rep, uint32_t len, uint32_t now, uint8_t *out)
{
    int h;
    anim_sent = 0;
    h = lcd_anim_handle_report(rep, len, now);
    memcpy(out, anim_rep, 64);
    return h ? anim_sent : -1;
}
EXPORT void sim_anim_poll(uint32_t now) { lcd_anim_poll(now); }
EXPORT int sim_anim_installing(void) { return lcd_anim_installing(); }
EXPORT int sim_anim_progress(int *out)
{
    uint32_t d = 0, t = 0;
    int r = lcd_anim_progress(&d, &t);
    out[0] = (int)d; out[1] = (int)t;
    return r;
}
/* out: n1 n2 delay delay2 write_bad read_busy erases programs busy_reads last_erase quiet */
EXPORT void sim_anim_stats(int *out)
{
    out[0] = anim_stock.n1; out[1] = anim_stock.n2; out[2] = anim_stock.delay_ms; out[3] = anim_stock.delay2_ms;
    out[4] = write_bad; out[5] = read_busy; out[6] = erases; out[7] = programs; out[8] = busy_reads;
    out[9] = (int)last_erase; out[10] = lcd_flash_quiet();
    out[11] = anim_stock.boot_n; out[12] = anim_stock.boot_delay_ms;
}
EXPORT void sim_anim_erase_busy(int n) { erase_busy = n; }
EXPORT void sim_lcd_flash_get(uint32_t addr, uint32_t n, uint8_t *out) { memcpy(out, flash + addr, n); }
EXPORT int sim_bus_erase(uint32_t a) { return lcd_bus_flash_erase_block(a); }
EXPORT int sim_bus_program(uint32_t a, const uint8_t *b, uint32_t n) { return lcd_bus_flash_program(a, b, n); }
EXPORT int sim_anim_parse(const uint8_t *area, uint32_t len, int *out)
{
    lcd_stock_t st = {1, 2, 3, 4, 0, 0};
    int r = lcd_anim_parse(area, len, &st);
    out[0] = st.n1; out[1] = st.n2; out[2] = st.delay_ms; out[3] = st.delay2_ms;
    return r;
}
EXPORT void sim_lcd_set_rems(int id) { rems_id[0] = (uint8_t)(id >> 8); rems_id[1] = (uint8_t)id; }
/* out: t_first_cmd t_sleep_out t_first_cmd_after_sleep n_reset_log reset_log[8] (bit31 = level) */
EXPORT void sim_lcd_timing(uint32_t *out)
{
    out[0] = t_first_cmd; out[1] = t_sleep_out; out[2] = t_after_sleep; out[3] = n_reset_log;
    memcpy(out + 4, reset_log, sizeof reset_log);
}

EXPORT int sim_lcd_page_step(int page, int dir, int n1, int n2, int npages)
{
    lcd_stock_t st = {(uint8_t)n1, (uint8_t)n2, 100, 0, 0, 0};
    return lcd_page_step((uint8_t)page, dir, &st, npages);
}

EXPORT void sim_lcd_stock_config(const uint8_t *sector, uint32_t len, int *out)
{
    lcd_stock_t st;
    lcd_stock_config(sector, len, &st);
    out[0] = st.n1; out[1] = st.n2; out[2] = st.delay_ms;
}

/* the dump path: reads through the same bus */
EXPORT int sim_lcd_bus_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    return lcd_bus_flash_read(addr, buf, len);
}
