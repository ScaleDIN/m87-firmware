/* M87 custom firmware v0.8: safe shell (USB + stock-compatible OTA updater + read-only dump)
 * plus a USB keyboard (matrix, Fn layer, media keys, knob, n-key rollover), settings in flash, and the LCD
 * (status pages, the two animations and the boot animation from the external flash, which can be replaced from the
 * settings page: lcd_anim.h; icons and pictures read-only), and the RGB LEDs (v0.8). The LCD and the LEDs start after USB and only in keyboard mode, never in
 * safe mode.
 *
 * The recovery path comes first and is unchanged from v0.2: clocks, watchdog kept running, OTA
 * self-test, dump, then USB. The keyboard is optional on top of it:
 *  - Esc safe mode: Esc held at plug-in -> the exact v0.2 device (USB + OTA + dump), no scanning.
 *  - Watchdog safe mode: if the previous reset was a watchdog timeout (something hung), the next
 *    boot is also safe mode, so a keyboard bug can't trap us in a reset loop. Power-cycle to leave.
 * The only thing before USB init that v0.2 didn't do is the Esc check (two GPIOs, ~6 ms, bounded).
 *
 * Not used on purpose: the SDK demo's platform_init() (it locks the flash and loops forever if
 * the flash ID is unknown), hal_flash_lock(), and the SDK custom-HID register-access commands.
 */
#include <string.h>
#include "driver.h"
#if !M87_BLE
#include "calibration.h"
#endif
#include "ota_core.h"
#include "hal_b91.h"
#include "usb_dev.h"
#include "dump.h"
#include "kb_core.h"
#include "kb_scan.h"
#include "kb_b91.h"
#include "kb_cfg.h"
#include "lcd_core.h"
#include "lcd_anim.h"
#include "via.h"
#include "via_frame.h"
#include "font_pack.h"
#include "lcd_b91.h"
#include "lcd_status.h"
#include "rtc.h"
#include "rtc_b91.h"
#include "rgb_core.h"
#include "rgb_layout.h"
#include "rgb_b91.h"
#include "rgb_preset.h"
#if M87_BLE
#include "ble/ble_kb.h"
#endif

/* Recovery marker checked by flasher/m87flash.py. Only images that implement the stock OTA
 * protocol with the bank-safe rule (ota_core.c) may carry it. */
static const char m87_marker[] __attribute__((used, aligned(4))) =
    "M87-OTA-SAFE-v1 safe-shell 0.8";

#define ESC_SAMPLES 5

/* ---------------------------------------------------------------- timing report (read-only diagnostics)
 *   host -> [5][0x30][n][0][flags u8: bit0 = zero the counters after replying, bit1 = page 2 (RGB) instead]
 *   dev  -> [5][0x30][44][0][ms u32][loops u32][usb_us u32][kb_us u32][lcd_us u32][lcd_max_us u32]
 *           [spi_us u32][spi_bytes u32][spi_xfers u32][frames u32][lcd_calls u32]
 *           [dma_bytes u32][dma_xfers u32][scan_us u32][core_us u32]             (since the last reset)
 *   scan_us = kb_scan_matrix alone (reading the keys), core_us = kb_core_scan (debounce, reports)
 *   spi_* = CPU-driven transfers (time spent waiting in them); dma_* = background transfers
 *   page 2: dev -> [5][0x30][20][0][rgb_us u32][rgb_max_us u32][rgb_frames u32][rgb_ma u32][rgb_refused u32]
 *   (rgb_ma = the current estimate of the last frame, rgb_core.h) */
#define CMD_TIMING 0x30u
static uint64_t g_t_usb, g_t_kb, g_t_lcd, g_t_scan, g_t_core;
static uint32_t g_t_lcd_max, g_loops, g_lcd_calls, g_t_since, g_frames_at;
static uint64_t g_t_rgb;
static uint32_t g_t_rgb_max, g_rgb_frames_at;

static void put32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void timing_rgb(int reset)
{
    uint8_t rep[64] = {5, CMD_TIMING, 20, 0};
    put32le(rep + 4, (uint32_t)(g_t_rgb / SYSTEM_TIMER_TICK_1US));
    put32le(rep + 8, g_t_rgb_max / SYSTEM_TIMER_TICK_1US);
    put32le(rep + 12, rgb_frames() - g_rgb_frames_at);
    put32le(rep + 16, rgb_last_ma());
    put32le(rep + 20, rgb_b91_refused());
    (void)usb_dev_send_in(rep, 64);
    if (reset) {
        g_t_rgb = 0;
        g_t_rgb_max = 0;
        g_rgb_frames_at = rgb_frames();
    }
}

static void timing_report(int reset)
{
    uint8_t rep[64] = {5, CMD_TIMING, 60, 0};
    uint64_t spi_t;
    uint32_t spi_b, spi_n, dma_b, dma_n, now = stimer_get_tick();
    lcd_stats_t st;
    lcd_b91_xfer_stats(&spi_t, &spi_b, &spi_n, reset);
    lcd_b91_dma_stats(&dma_b, &dma_n, reset);
    lcd_get_stats(&st);
    put32le(rep + 4, (now - g_t_since) / SYSTEM_TIMER_TICK_1MS);
    put32le(rep + 8, g_loops);
    put32le(rep + 12, (uint32_t)(g_t_usb / SYSTEM_TIMER_TICK_1US));
    put32le(rep + 16, (uint32_t)(g_t_kb / SYSTEM_TIMER_TICK_1US));
    put32le(rep + 20, (uint32_t)(g_t_lcd / SYSTEM_TIMER_TICK_1US));
    put32le(rep + 24, g_t_lcd_max / SYSTEM_TIMER_TICK_1US);
    put32le(rep + 28, (uint32_t)(spi_t / SYSTEM_TIMER_TICK_1US));
    put32le(rep + 32, spi_b);
    put32le(rep + 36, spi_n);
    put32le(rep + 40, st.frames - g_frames_at);
    put32le(rep + 44, g_lcd_calls);
    put32le(rep + 48, dma_b);
    put32le(rep + 52, dma_n);
    put32le(rep + 56, (uint32_t)(g_t_scan / SYSTEM_TIMER_TICK_1US));
    put32le(rep + 60, (uint32_t)(g_t_core / SYSTEM_TIMER_TICK_1US));
    (void)usb_dev_send_in(rep, 64);
    if (reset) {
        g_t_usb = g_t_kb = g_t_lcd = g_t_scan = g_t_core = 0;
        g_t_lcd_max = g_loops = g_lcd_calls = 0;
        g_t_since = now;
        g_frames_at = st.frames;
    }
}

static uint32_t now_ms(void);
static int g_safe_mode;

/* ---------------------------------------------------------------- LED finder (settings page, keyboard mode only)
 *   host -> [5][0x31][1][0][led u8: 0-103 = light only that LED (white, dim) for up to 10 s; other = end]
 *   dev  -> [5][0x31][2][0][status u8: 0 ok, 1 not in safe mode][led lit, 0xFF = none] */
#define CMD_LED_TEST 0x31u

/* ---------------------------------------------------------------- live status (settings page preview, protocol 15)
 *   host -> [5][0x2D][0][0]
 *   dev  -> [5][0x2D][13][0][status u8: 0 ok, 1 safe mode][leds][link][link_st][mac][bat][wpm u16][keys_today u32]
 *           [rssi s8: dBm, 0 = no radio link] (protocol 17)
 *   the values the status page draws (lcd_status.h): host LEDs, connection, battery (255 = no reading) */
#define CMD_STATUS 0x2Du
/* start-up lighting (protocol 19): host -> [5][0x2E][0][0]  plays it now as set (live settings)
 *   dev -> [5][0x2E][3][0][status: 0 playing, 1 safe mode, 2 none set / lighting off][len_ms u16] */
#define CMD_RGB_INTRO 0x2Eu
static uint32_t intro_ms(void);
static void status_reply(void);

#if M87_BLE
static uint32_t g_host_ms;                    /* last report from the host (OTA, settings, animations) */
static int g_reply_ble;                       /* the last command came over Bluetooth: replies go back there */
static void on_command(const uint8_t *data, uint32_t len, int from_ble);

static void on_out_report(const uint8_t *data, uint32_t len)   /* USB */
{
    g_reply_ble = 0;
    on_command(data, len, 0);
}

/* the reply hook (usb_dev_send_in): Bluetooth replies wait up to 50 ms for room, like USB */
static int reply_ble(const uint8_t *data, uint32_t len)
{
    uint32_t start;
    if (!g_reply_ble || len != 64) return -2;
    start = stimer_get_tick();
    for (;;) {
        int r = ble_kb_send_vendor(data);
        if (r <= 0) return r;
        if (stimer_get_tick() - start > 50u * SYSTEM_TIMER_TICK_1MS) return -1;
    }
}

/* settings commands inside VIA packets (via_frame.h: the 2.4 GHz dongle, or USB interface 4): the reply a command
 * sends is caught here instead of going out */
static uint8_t g_cap[64];
static int g_cap_on, g_cap_n;

static int reply_hook(const uint8_t *data, uint32_t len)
{
    if (g_cap_on) {
        if (!g_cap_n++ && len == 64) memcpy(g_cap, data, 64);
        else if (g_cap_n == 1) g_cap_n = 0;      /* not a settings reply: as if none */
        return 0;
    }
    return reply_ble(data, len);
}

/* settings commands from the Bluetooth host (report 5, as USB). Never the updater (0x02) or the flash readout
 * (0x10-0x12): firmware goes in over USB only, so recovery always has the cable. */
static void ble_commands(void)
{
    uint8_t rep[64];
    while (ble_kb_vendor_pop(rep)) {
        if (rep[1] == 0x02 || (rep[1] >= 0x10 && rep[1] <= 0x12)) continue;
        g_reply_ble = 1;
        on_command(rep, 64, 1);
    }
}

static void on_command(const uint8_t *data, uint32_t len, int from_ble)
#else
static void on_out_report(const uint8_t *data, uint32_t len)
#endif
{
#if M87_BLE
    g_host_ms = now_ms() | 1u;
    (void)from_ble;
#endif
    if (len >= 5 && data[0] == 5 && data[1] == CMD_TIMING) {
        if (data[4] & 2) timing_rgb(data[4] & 1);
        else timing_report(data[4] & 1);
        return;
    }
#if M87_BLE
    if (len >= 5 && data[0] == 5 && data[1] == 0x2F) {   /* 2.4 GHz diagnostics (test build): [sub 0 read, 1 test key] */
        uint8_t rep[64] = {5, 0x2F, 60, 0};
        if (data[4] == 1) {                               /* 'A' down, then all released, through the dongle link */
            static const uint8_t down[8] = {0, 0, 0x04, 0, 0, 0, 0, 0}, up[8] = {0};
            rf24_push(0x24, down, 8);
            rf24_push(0x24, up, 8);
        }
        if (data[4] == 6) {                               /* 6: fake battery reading [mv u16] (0 = off), RAM only */
            ble_batt_fake(data[5] | data[6] << 8);
            rep[4] = (uint8_t)ble_batt_mv(); rep[5] = (uint8_t)(ble_batt_mv() >> 8); rep[6] = (uint8_t)ble_batt_pct();
            (void)usb_dev_send_in(rep, 64);
            return;
        }
        if (data[4] == 4) rf24_diag_log(&rep[4], data[5]);   /* 4: exchange log after the last tunnel command */
        else if (data[4] == 3) rf24_diag_long(&rep[4]);   /* 3: the last long packet from the dongle */
        else rf24_diag(&rep[4]);
        (void)usb_dev_send_in(rep, 64);
        return;
    }
#endif
    if (len >= 4 && data[0] == 5 && data[1] == CMD_STATUS) {
        status_reply();
        return;
    }
    if (len >= 4 && data[0] == 5 && data[1] == CMD_RGB_INTRO) {   /* play the start-up lighting now (live settings) */
        uint8_t rep[64] = {5, CMD_RGB_INTRO, 3, 0, 1};
        if (!g_safe_mode) {
            const kb_settings_t *s = kb_cfg_live();
            const uint32_t n = intro_ms();
            rep[4] = s->rgb2.intro && (s->rgb.flags & RGB_FLAG_ON) && s->rgb.bright ? 0 : 2;
            if (!rep[4]) rgb_intro_start(now_ms(), n);
            rep[5] = (uint8_t)n; rep[6] = (uint8_t)(n >> 8);
        }
        (void)usb_dev_send_in(rep, 64);
        return;
    }
    if (len >= 5 && data[0] == 5 && data[1] == CMD_LED_TEST) {
        uint8_t rep[64] = {5, CMD_LED_TEST, 2, 0, 1, 0xFF};
        if (!g_safe_mode) {
            int lit = rgb_test(data[4], now_ms());
            rep[4] = 0;
            rep[5] = (uint8_t)(lit < 0 ? 0xFF : lit);
        }
        (void)usb_dev_send_in(rep, 64);
        return;
    }
    if (!g_safe_mode && rgb_preset_handle_report(data, len)) {   /* RGB presets (0x28 / 0x29) */
        return;
    }
    if (!g_safe_mode && lcd_anim_handle_report(data, len, now_ms())) {   /* animations (0x32-0x39) */
        return;
    }
    if (!g_safe_mode && font_pack_handle_report(data, len)) {   /* font pack (0x3A-0x3D) */
        return;
    }
    if (kb_cfg_handle_report(data, len)) {  /* settings (0x20-0x25) */
        return;
    }
    if (rtc_handle_report(data, len, now_ms())) {   /* clock (0x26 / 0x27), keyboard mode only */
        return;
    }
    if (!dump_handle_report(data, len)) {   /* read-only flash readout (0x10-0x12) */
        ota_handle_report(data, len);
    }
}

/* ---------------------------------------------------------------- keyboard task (normal mode only) */
static uint32_t g_next_scan, g_scan_ms;     /* g_scan_ms: one per matrix scan (~1 ms) */
static uint8_t g_kb_rep[8], g_have_kb;
static uint8_t g_nkro_rep[KB_NKRO_LEN], g_have_nkro;
static uint8_t g_route_nkro;               /* keys currently go out on: 1 = NKRO interface 3, 0 = boot interface 1 */
static uint8_t g_clear_old;                /* after a switch: the old interface still has to get "all released" */
static uint16_t g_cons, g_have_cons;

/* ---------------------------------------------------------------- milliseconds since boot (no wrap at 179 s) */
static uint32_t g_ms, g_ms_tick;

static uint32_t now_ms(void)
{
    uint32_t t = stimer_get_tick(), d = t - g_ms_tick;
    if (d >= SYSTEM_TIMER_TICK_1MS) {
        uint32_t n = d / SYSTEM_TIMER_TICK_1MS;
        g_ms += n;
        g_ms_tick += n * SYSTEM_TIMER_TICK_1MS;
    }
    return g_ms;
}

/* ---------------------------------------------------------------- LCD (normal mode only) */
static lcd_stock_t g_stock;
static int g_lcd_boot;                    /* the screen plays its boot animation now (start-up lighting's length) */

static void via_report(uint8_t rep[32])
{
#if M87_BLE
    if (rep[0] == VIAF_ID) {                      /* a settings-page command in pieces (via_frame.h) */
        uint8_t cmd[64];
        if (!via_frame_in(rep, cmd)) return;
        if (cmd[1] == 0x02 || (cmd[1] >= 0x10 && cmd[1] <= 0x12)) {   /* never the updater or the flash readout */
            via_frame_answer(rep, 0, VIAF_E_REFUSED);
            return;
        }
        g_reply_ble = 0;
        g_cap_on = 1;
        g_cap_n = 0;
        on_command(cmd, 64, 0);
        g_cap_on = 0;
        via_frame_answer(rep, g_cap_n == 1 ? g_cap : 0, 0);
        return;
    }
#endif
    via_handle(rep, g_scan_ms);                   /* keymap edits: saved after the quiet time (kb_cfg_poll) */
}

static void anim_send(const uint8_t rep[64])
{
    (void)usb_dev_send_in(rep, 64);
}

static void lcd_start(void)
{
    uint8_t rec[64], newest[64];
    int found = 0;
    /* stock's screen config (frame counts, delay): newest record in internal 0x83000, read-only */
    for (uint32_t off = 0; off < 0x1000u; off += sizeof rec) {
        flash_dread(0x83000u + off, sizeof rec, rec);
        if (rec[0] != 0xFF) {
            for (unsigned i = 0; i < sizeof rec; i++) newest[i] = rec[i];
            found = 1;
        }
    }
    lcd_stock_config(found ? newest : 0, found ? sizeof newest : 0, &g_stock);
    lcd_b91_bus_init();
    lcd_b91_pins_init();
    {                                             /* font pack at 0xB0000: the CPU sees flash from our bank on */
        /* the boot bank's offset changes how flash is mapped; rather than assume, try the plausible mappings (reading
         * a wrong one is harmless) and keep the one that matches a direct read: INFO reports which */
        uint32_t run = hal_b91_running_base();
        const uint8_t *xip[4] = {
            (const uint8_t *)(uintptr_t)(0x20000000u + ((FONT_PACK_BASE - run) & 0xFFFFFu)),   /* offset taken off */
            (const uint8_t *)(uintptr_t)(0x20000000u + (FONT_PACK_BASE ^ run)),                 /* offset as XOR */
            (const uint8_t *)(uintptr_t)(0x20000000u + FONT_PACK_BASE),                        /* not remapped */
            (const uint8_t *)(uintptr_t)(0x20000000u + ((FONT_PACK_BASE + run) & 0xFFFFFu)),   /* offset added */
        };
        font_pack_on_change(lcd_redraw);
        (void)font_pack_init(hal_b91_font_hal(), xip, 4);
    }
    lcd_anim_init(&g_stock, anim_send);           /* g_stock = stock's own counts here: kept for "factory" */
    (void)lcd_anim_load(&g_stock);                /* installed animations: their counts and delays */
    g_lcd_boot = !(kb_cfg_live()->lcd_flags & KB_LCD_NO_BOOT_ANIM);
    if (lcd_init(&g_stock, g_lcd_boot, now_ms()) != 0) g_lcd_boot = 0;
}

/* start-up lighting (rgb_core.h): its length, intro_len 0 = the screen's boot animation (3 s when it plays none) */
static uint32_t intro_ms(void)
{
    const kb_rgb2_t *r2 = &kb_cfg_live()->rgb2;
    uint32_t n, d;
    if (r2->intro_len) return r2->intro_len * 100u;
    if (!g_lcd_boot) return RGB_INTRO_DEFAULT_MS;
    n = g_stock.boot_n ? g_stock.boot_n : LCD_BOOT_FRAMES;
    d = g_stock.boot_delay_ms ? g_stock.boot_delay_ms : g_stock.delay_ms;
    n *= d ? d : 100u;
    return n < 500u ? 500u : n > 10000u ? 10000u : n;
}

/* ---------------------------------------------------------------- typing statistics for the status page
 * Keys per second over the last 60 s (WPM = keys / 5), keys per minute for the last 30 minutes, keys today
 * (since midnight by the keyboard clock; since plug-in without one). */
static uint16_t g_sec_keys[60];
static uint16_t g_min_keys;
static uint32_t g_stat_sec, g_last_presses, g_keys_today;
static uint8_t g_hist[LCD_HIST_MIN], g_today_day;
static lcd_status_t g_status;

static void status_reply(void)
{
    uint8_t rep[64] = {5, CMD_STATUS, 13, 0, 1};
    if (!g_safe_mode) {
        rep[4] = 0;
        rep[5] = g_status.leds; rep[6] = g_status.link; rep[7] = g_status.link_st; rep[8] = g_status.mac;
        rep[9] = g_status.bat;
        rep[10] = (uint8_t)g_status.wpm; rep[11] = (uint8_t)(g_status.wpm >> 8);
        put32le(rep + 12, g_status.keys_today);
        rep[16] = (uint8_t)g_status.rssi;
    }
    (void)usb_dev_send_in(rep, 64);
}

/* ---------------------------------------------------------------- pop-up for Fn lighting keys (1.5 s on the LCD) */
#define POP_MS 1500u
static uint32_t g_pop_until;

static void pop(const char *text, int bar, uint16_t col, uint32_t ms)
{
    unsigned i = 0;
    for (; text[i] && i < sizeof g_status.pop; i++) {            /* capitals; other characters as spaces */
        char c = text[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == ',' || c == '-' ||
              c == '/' || c == ':' || c == '%')) c = ' ';
        g_status.pop[i] = c;
    }
    for (; i < sizeof g_status.pop; i++) g_status.pop[i] = 0;
    g_status.pop_bar = (uint8_t)(bar < 0 ? 0 : 1 + bar * 254 / 255);
    g_status.pop_col = col;
    g_pop_until = ms + POP_MS;
}

static void put_num(char *d, unsigned v)                      /* decimal, no leading zeros */
{
    char t[4];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 3);
    while (n) *d++ = t[--n];
    *d = 0;
}

/* Fn+Space (0x7F0A, stock's USER10) held: "BATTERY 73%" with a level bar, kept up while the key is held. Stock
 * lit the number row instead; the screen says it in one line. */
static uint8_t g_bat_hold;

static void bat_pop(uint32_t ms)
{
#if M87_BLE
    if (ble_batt_mv()) {
        char t[16] = "BATTERY ";
        unsigned p = (unsigned)ble_batt_pct();
        put_num(t + 8, p);
        memcpy(t + strlen(t), "%", 2);
        pop(t, (int)(p * 255u / 100u), 0, ms);
        return;
    }
#endif
    pop("NO BATTERY INFO", -1, 0, ms);
}

static void bat_poll(uint32_t ms)
{
    if (!g_bat_hold) return;
    if (!kb_core_code_held(0x7F0A)) g_bat_hold = 0;          /* the pop-up stays its usual 1.5 s after */
    else bat_pop(ms);
}

static const char *const FX_NAME[RGB_EFFECTS] = {"SOLID", "BREATHE", "WAVE", "SPIRAL", "REACTIVE", "RIPPLE", "STARS", "CUSTOM"};

static void pop_rgb(uint16_t code, const kb_rgb_t *r, uint32_t ms)
{
    char t[16] = "";
    uint8_t c[3];
    switch (code) {
    case 0x7820: pop((r->flags & RGB_FLAG_ON) ? "LIGHTS ON" : "LIGHTS OFF", -1, 0, ms); return;
    case 0x7821: case 0x7822: pop(FX_NAME[r->effect % RGB_EFFECTS], -1, 0, ms); return;
    case 0x7823: case 0x7824:
        rgb_hsv(r->hue, 255, 255, c);
        memcpy(t, "COLOUR ", 7); put_num(t + 7, r->hue);
        pop(t, r->hue, (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | (c[2] >> 3)), ms); return;
    case 0x7825: case 0x7826: memcpy(t, "SATURATION ", 11); put_num(t + 11, r->sat); pop(t, r->sat, 0, ms); return;
    case 0x7827: case 0x7828: memcpy(t, "BRIGHTNESS ", 11); put_num(t + 11, r->bright); pop(t, r->bright, 0, ms); return;
    case 0x7829: case 0x782A:
        memcpy(t, "SPEED ", 6); put_num(t + 6, r->speed + 1u); memcpy(t + 7, "/5", 3);
        pop(t, (r->speed + 1) * 255 / RGB_SPEEDS, 0, ms); return;
    default: return;
    }
}

static void stats_poll(uint32_t ms)
{
    uint32_t sec = ms / 1000u, p = kb_core_presses(), d = p - g_last_presses;
    rtc_time_t t;
    int ok = rtc_now(ms, &t);
    g_last_presses = p;
    while (g_stat_sec < sec) {                   /* a new second (or several, if the loop was held up) */
        g_stat_sec++;
        g_sec_keys[g_stat_sec % 60u] = 0;
        if (g_stat_sec % 60u == 0) {             /* a new minute: push the last one into the graph */
            uint32_t w = g_min_keys / 5u;
            for (int i = 0; i < LCD_HIST_MIN - 1; i++) g_hist[i] = g_hist[i + 1];
            g_hist[LCD_HIST_MIN - 1] = (uint8_t)(w > 255 ? 255 : w);
            g_min_keys = 0;
        }
    }
    if (d) {
        g_sec_keys[g_stat_sec % 60u] = (uint16_t)(g_sec_keys[g_stat_sec % 60u] + d);
        g_min_keys = (uint16_t)(g_min_keys + d);
        g_keys_today += d;
    }
    if (ok && t.day != g_today_day) {            /* midnight (or the clock was set to another day) */
        if (g_today_day) g_keys_today = 0;
        g_today_day = t.day;
    }
    {
        uint32_t sum = 0;
        for (int i = 0; i < 60; i++) sum += g_sec_keys[i];
        g_status.wpm = (uint16_t)(sum / 5u);
    }
    g_status.time_ok = (uint8_t)ok;
    if (ok) {
        g_status.hour = t.hour; g_status.min = t.min; g_status.sec = t.sec;
        g_status.wday = t.wday; g_status.day = t.day; g_status.month = t.month; g_status.year = t.year;
    }
    g_status.leds = usb_dev_kb_leds();
#if M87_BLE
    if (ble_kb_connected()) g_status.leds = ble_kb_host_leds();   /* Bluetooth: the paired host's Caps / Num / Scroll */
    if (rf24_linked()) g_status.leds = rf24_leds();     /* 2.4 GHz: the lock lights in the dongle's acks (likely) */
#endif
    g_status.keys_today = g_keys_today;
    for (int i = 0; i < LCD_HIST_MIN; i++) g_status.hist[i] = g_hist[i];
}

#if M87_BLE
/* ---------------------------------------------------------------- Bluetooth host slots (Fn+Q / W / E, as stock)
 * Tap another slot's key: switch to that host. Hold the current slot's key 3 s: forget its host and pair a new one.
 * The screen pops up the slot and its state whenever that changes. */
#define BT_HOLD_MS 3000u
/* Sleep (stock's timings, re/ notes 2026-11-28): no key for 60 s while not connected (pairing or waiting for the
 * host), 30 min while connected. Only on battery; never while a settings save, an install or a host command is
 * in progress. Waking (key, knob, switch, USB cable) starts the keyboard again from boot. */
#define BT_SLEEP_IDLE_MS  60000u
#define BT_SLEEP_CONN_MS  (30u * 60u * 1000u)
#define BT_BLINK_PAIR_MS  250u                /* half periods: fast while pairing, slow while waiting */
#define BT_BLINK_WAIT_MS  750u
static int g_ble;                            /* 1 = switch on Bluetooth and the stack came up */
static int g_rf24;                           /* 1 = switch on 2.4G and a stock dongle pairing exists (rf24.c) */
static int g_sw_pa7, g_sw_pc1;               /* raw switch pins as read at boot (start-up log, 2.4G chip) */
static uint16_t g_bt_hold;                   /* key being held on the current slot, 0 = none */
static uint32_t g_bt_hold_ms;
static uint32_t g_bt_active_ms;              /* last key / state change (sleep timer) */

static void bt_pop(uint32_t ms)
{
    static const char *const what[] = { "OFF", "PAIRING", "WAITING", "CONNECTED" };
    char t[16] = "BT1 ";
    t[2] = (char)('1' + ble_kb_slot());
    memcpy(t + 4, what[ble_kb_state() & 3], strlen(what[ble_kb_state() & 3]) + 1);
    pop(t, -1, 0, ms);
}

static void bt_key(uint16_t code, uint32_t ms)
{
    int slot = code - 0x7F01;
    if (!g_ble) { pop("BLUETOOTH OFF", -1, 0, ms); return; }
    if (slot != ble_kb_slot()) {
        ble_kb_select(slot);
        g_bt_hold = 0;
        bt_pop(ms);
    } else {
        g_bt_hold = code;
        g_bt_hold_ms = ms;
        bt_pop(ms);
    }
}

/* Fn+R (0x7F00, stock's USER00) held 3 s in 2.4G mode: pair a new dongle (rf24.c, up to 60 s). The R key blinks
 * blue fast while searching, as stock's Q/W/E do for Bluetooth. */
static uint32_t g_rf_hold_ms;
static uint8_t g_rf_hold, g_rf_was_search;

static void rf_key(uint32_t ms)
{
    if (!g_rf24) { pop("2.4G OFF", -1, 0, ms); return; }
    g_rf_hold = 1;
    g_rf_hold_ms = ms;
}

static void rf_poll(uint32_t ms)
{
    int search;
    if (!g_rf24) return;
    if (g_rf_hold) {
        uint32_t held = ms - g_rf_hold_ms;
        if (!kb_core_code_held(0x7F00)) {
            g_rf_hold = 0;
        } else if (held >= BT_HOLD_MS) {
            g_rf_hold = 0;
            rf24_pair_start();
        } else if (held >= 500u) {
            pop("HOLD TO PAIR", (int)(held * 255u / BT_HOLD_MS), 0, ms);
        }
    }
    search = rf24_searching();
    if (search) {
        pop("2.4G PAIRING", -1, 0, ms);
        g_bt_active_ms = ms;                 /* no idle sleep while searching */
    } else if (g_rf_was_search) {
        pop(rf24_linked() ? "2.4G PAIRED" : "2.4G NOT FOUND", -1, 0, ms);
    }
    if (search || g_rf_was_search) {
        static const uint8_t blue[3] = {0, 0, 200}, dark[3] = {0, 0, 0};
        uint8_t k = rgb_led_of_key[34];      /* R */
        int lit = search && (int)((ms / BT_BLINK_PAIR_MS) & 1u);
        rgb_indicator(search && k != 0xFF ? k : -1, lit ? blue : dark);
    }
    g_rf_was_search = (uint8_t)search;
}

/* Deep sleep after stock's idle times, in Bluetooth and 2.4G mode: no key for 60 s while not connected (no host /
 * no dongle answering), 30 min while connected. Only on battery; never while a settings save, an install or a host
 * command is in progress. Waking (key, knob, switch, USB cable) starts the keyboard again from boot. */
static void idle_sleep(uint32_t ms, int connected)
{
    uint32_t p = kb_core_presses(), limit;
    static uint32_t presses;
    if (!kb_core_idle() || p != presses) { g_bt_active_ms = ms; presses = p; }
    limit = connected ? BT_SLEEP_CONN_MS : BT_SLEEP_IDLE_MS;
    if (ms - g_bt_active_ms >= limit && !gpio_get_level(GPIO_PE3) && !kb_cfg_save_pending() &&
        !lcd_anim_installing() && !(g_host_ms && ms - g_host_ms < 3000u)) {
        if (g_ble) ble_kb_disconnect();
        ble_sleep_now(0);
    }
}

static void bt_poll(uint32_t ms)
{
    static int last = -1;
    int now;
    if (!g_ble) return;
    if (g_bt_hold) {
        uint32_t held = ms - g_bt_hold_ms;
        if (!kb_core_code_held(g_bt_hold)) {
            g_bt_hold = 0;
        } else if (held >= BT_HOLD_MS) {
            g_bt_hold = 0;
            ble_kb_repair();
            last = -1;                       /* show "PAIRING" even if the slot was already empty */
        } else if (held >= 500u) {
            pop("HOLD TO PAIR", (int)(held * 255u / BT_HOLD_MS), 0, ms);
            return;
        }
    }
    if (ble_kb_passkey_active()) {           /* the code as it's typed, until Enter */
        char t[16];
        ble_kb_passkey_text(t);
        pop(t, -1, 0, ms);
        g_bt_active_ms = ms;
        return;
    }
    now = ble_kb_slot() << 4 | ble_kb_state();
    if (now != last) {
        if (last >= 0 || ble_kb_state() != BLE_ST_WAITING) bt_pop(ms);   /* at boot: quiet while just waiting */
        last = now;
        g_bt_active_ms = ms;                 /* a state change counts as activity */
    }
    {                                        /* the host's key (Q / W / E) blinks blue, as stock; off when connected */
        static const uint8_t blue[3] = {0, 0, 200}, dark[3] = {0, 0, 0};
        int st = ble_kb_state(), led = -1, lit = 0;
        uint8_t k = rgb_led_of_key[31 + ble_kb_slot()];
        if (k != 0xFF && st == BLE_ST_PAIRING) { led = k; lit = (int)((ms / BT_BLINK_PAIR_MS) & 1u); }
        if (k != 0xFF && st == BLE_ST_WAITING) { led = k; lit = (int)((ms / BT_BLINK_WAIT_MS) & 1u); }
        rgb_indicator(led, lit ? blue : dark);
    }
    idle_sleep(ms, ble_kb_state() == BLE_ST_CONNECTED);
}
#endif

static void lcd_poll(void)
{
    const kb_settings_t *s = kb_cfg_live();
    lcd_inputs_t in;
    uint16_t code;
    uint32_t ms = now_ms();
    while (kb_core_pop_vendor(&code)) {
        if (rgb_is_key(code)) {                           /* Fn RGB shortcuts: live now, saved after a quiet time */
            kb_rgb_t r = s->rgb;
            if (rgb_key(&r, code)) kb_cfg_set_rgb(&r, 0, g_scan_ms);
            pop_rgb(code, &r, ms);                        /* also at the end of a range: shows where it is */
        } else if (code == 0x7F05 || code == 0x7F06) {   /* Fn+PgUp / Fn+PgDn: next / previous RGB preset */
            static int cur = -1;
            int n = rgb_preset_step(cur, code == 0x7F05 ? 1 : -1);
            kb_rgb_t r = s->rgb;
            kb_rgb2_t r2 = s->rgb2;
            if (n >= 0 && rgb_preset_apply(n, &r, &r2)) {
                char name[RGB_PRESET_NAME + 1];
                cur = n;
                kb_cfg_set_rgb(&r, &r2, g_scan_ms);
                if (!rgb_preset_name(n, name) || !name[0]) { memcpy(name, "PRESET ", 7); put_num(name + 7, (unsigned)n + 1u); }
                pop(name, -1, 0, ms);
            } else if (n < 0) {
                pop("NO PRESETS", -1, 0, ms);
            }
        } else if (code == 0x7F09) {                            /* Fn+Tab: Mac mode on / off (Alt <-> Cmd), saved */
            uint8_t f = (uint8_t)(s->kb_flags ^ KB_FLAG_MAC);
            kb_cfg_set_kb_flags(f, g_scan_ms);
            pop((f & KB_FLAG_MAC) ? "MAC MODE" : "WINDOWS MODE", -1, 0, ms);
        } else if (code == 0x7F04) {                            /* Fn+Left Win: Win key lock on / off, saved (stock USER04) */
            if (s->kb_flags & KB_FLAG_MAC) {
                pop("MAC: NO WIN LOCK", -1, 0, ms);             /* Cmd is needed on a Mac: the lock is Windows only */
            } else {
                uint8_t f = (uint8_t)(s->kb_flags ^ KB_FLAG_WINLOCK);
                kb_cfg_set_kb_flags(f, g_scan_ms);
                pop((f & KB_FLAG_WINLOCK) ? "WIN KEY LOCKED" : "WIN KEY UNLOCKED", -1, 0, ms);
            }
        } else if (code == 0x7F0A) {                            /* Fn+Space held: the battery level (stock USER10) */
            g_bat_hold = 1;
            bat_pop(ms);
        } else if (code == 0x7F0C || code == 0x7F0D) {          /* Fn+knob: screen brighter / dimmer, saved */
            int d = (int)s->screen.dim + (code == 0x7F0C ? -1 : 1);
            char t[16] = "SCREEN ";
            unsigned lv;
            if (d < 0) d = 0;
            if (d > LCD_DIM_MAX) d = LCD_DIM_MAX;
            kb_cfg_set_lcd_dim((uint8_t)d, g_scan_ms);
            lcd_b91_set_dim((uint8_t)d);
            lv = (unsigned)(LCD_DIM_MAX + 1 - d);                 /* level 10 (full) .. 1 */
            put_num(t + 7, lv);
            memcpy(t + strlen(t), "/10", 4);
            pop(t, (int)(lv * 255u / (LCD_DIM_MAX + 1)), 0, ms);
        } else if (code == 0x7F07 || code == 0x7F08) {          /* Fn+End next / Fn+Home previous page */
            kb_cfg_set_lcd_page(lcd_page_step(s->lcd_page, code == 0x7F07 ? 1 : -1, &g_stock, s->screen.npages),
                                g_scan_ms);
#if M87_BLE
        } else if (code >= 0x7F01 && code <= 0x7F03) {          /* Fn+Q / W / E: Bluetooth host 1 / 2 / 3 */
            bt_key(code, ms);
        } else if (code == 0x7F00) {                            /* Fn+R: pair a 2.4 GHz dongle (held 3 s) */
            rf_key(ms);
#endif
        }
    }
    bat_poll(ms);
#if M87_BLE
    bt_poll(ms);
    rf_poll(ms);
    if (g_rf24) idle_sleep(ms, rf24_linked());          /* 2.4G: the same sleep as Bluetooth */
    if (g_rf24) {   /* the dongle says the PC sleeps (B3): deep sleep 3 s later, as stock, unless a key is pressed meanwhile;
                     * same conditions as idle_sleep (battery only, no save / install / host command running) */
        static uint32_t pc_ms, presses;
        uint32_t p = kb_core_presses();
        if (rf24_host_asleep()) { pc_ms = ms | 1u; presses = p; }
        if (pc_ms && (p != presses || !kb_core_idle())) pc_ms = 0;
        if (pc_ms && ms - pc_ms >= 3000u && !gpio_get_level(GPIO_PE3) && !kb_cfg_save_pending() &&
            !lcd_anim_installing() && !(g_host_ms && ms - g_host_ms < 3000u) && !rf24_searching())
            ble_sleep_now(0);
    }
    {   /* Empty battery (stock's 0 % level for 30 s, no cable), in every switch position: say so for 3 s, then deep
         * sleep until the USB cable is plugged in. Not during a settings save or an install (flash writes). */
        static uint32_t empty_ms;
        if (ble_batt_empty() && !gpio_get_level(GPIO_PE3)) {
            if (!empty_ms) empty_ms = ms | 1u;
            pop("BATTERY EMPTY", -1, 0, ms);
            if (ms - empty_ms >= 3000u && !kb_cfg_save_pending() && !lcd_anim_installing()) {
                if (g_ble) ble_kb_disconnect();
                ble_sleep_now(1);
            }
        } else {
            empty_ms = 0;
        }
    }
#endif
    lcd_b91_set_dim(s->screen.dim);                     /* settings page / reset / load: follow the live setting */
    rtc_poll(ms, kb_core_idle());                       /* hourly clock-chip resync, only while no key is held */
    stats_poll(ms);
    g_status.mac = (s->kb_flags & KB_FLAG_MAC) ? 1                /* LINK / OS widgets: bit0 Mac mode, */
                 : (s->kb_flags & KB_FLAG_WINLOCK) ? 2 : 0;       /* bit1 the Win key lock (Windows mode only) */
    g_status.link = 0;
    g_status.link_st = usb_dev_configured() ? 3 : 2;
    g_status.blink = 0;
    g_status.bat = 255;                                 /* BATT widget: no reading (USB-only build, safe mode) */
#if M87_BLE
    if (ble_batt_mv()) g_status.bat = (uint8_t)ble_batt_pct();
    {                                                   /* SIGNAL widget: once a second, so the page isn't redrawn more */
        static uint32_t rssi_ms;
        static int8_t rssi;
        if (ms - rssi_ms >= 1000u) {
            rssi_ms = ms;
            rssi = (int8_t)(g_ble ? ble_kb_rssi() : g_rf24 ? rf24_rssi() : 0);
        }
        g_status.rssi = rssi;
    }
    if (!g_ble && g_sw_pa7 && !g_sw_pc1) g_status.link = 4;      /* switch on 2.4G */
    if (g_rf24) {
        int st = rf24_state();
        g_status.link_st = (uint8_t)st;
        g_status.blink = (uint8_t)(st == BLE_ST_WAITING ? (ms / BT_BLINK_WAIT_MS) & 1u : 0u);
    }
    if (g_ble) {
        int st = ble_kb_state();
        g_status.link = (uint8_t)(1 + ble_kb_slot());
        g_status.link_st = (uint8_t)st;
        g_status.blink = (uint8_t)(st == BLE_ST_PAIRING ? (ms / BT_BLINK_PAIR_MS) & 1u
                                   : st == BLE_ST_WAITING ? (ms / BT_BLINK_WAIT_MS) & 1u : 0u);
    }
#endif
    in.page = s->lcd_page;
    {                                                   /* installing animations: "ANIMATION 12/69" and a bar */
        uint32_t done, total;
        if (lcd_anim_progress(&done, &total)) {
            char t[16] = "ANIMATION ";
            unsigned k;
            put_num(t + 10, done);
            k = (unsigned)strlen(t);
            t[k] = '/';
            put_num(t + k + 1, total);
            pop(t, (int)(done * 255u / total), 0, ms);      /* the same text and bar: no redraw */
        }
    }
    if (g_status.pop[0] && (int32_t)(ms - g_pop_until) >= 0) g_status.pop[0] = 0;   /* pop-up over */
    if (g_status.pop[0] && in.page >= KB_LCD_PAGE_ANIM1) in.page = 0;   /* on an animation: the first status page */
    in.delay_ms = s->lcd_delay_ms;
    in.status = &g_status;
    in.screen = &s->screen;
    lcd_anim_poll(ms);
    lcd_task(ms, &in);
}

#if M87_BLE
/* Bluetooth bench build (docs/WIRELESS_PLAN.md step 2). Slide switch (HARDWARE_MAP.md "Connection mode"):
 * PA7 low + PC1 high = Bluetooth. Read once at boot, like stock. PA7 is also SWS: only its input is enabled. */
static int mode_switch_bt(void)
{
    gpio_input_en(GPIO_PA7);
    gpio_function_en(GPIO_PC1);
    gpio_output_dis(GPIO_PC1);
    gpio_input_en(GPIO_PC1);
    gpio_set_up_down_res(GPIO_PC1, GPIO_PIN_PULLUP_10K);
    delay_us(100);
    g_sw_pa7 = gpio_get_level(GPIO_PA7) ? 1 : 0;
    g_sw_pc1 = gpio_get_level(GPIO_PC1) ? 1 : 0;
    return !g_sw_pa7 && g_sw_pc1;
}

/* The switch moved while running: restart into the new mode, as if powered up there (USB + OTA come back first,
 * as on every boot). Not in the first 10 s after boot, so a wrong read can't keep USB from coming up; the reference
 * is the first read made here. Checked every 100 ms; the new position has to hold 5 reads (0.5 s, bounce), and the
 * restart waits until no host report came for 3 s (a firmware update, animation install or settings write in
 * progress) and no settings save is pending. */
static void mode_switch_poll(uint32_t ms)
{
    static uint32_t next;
    static int boot_bt = -1, same;
    int bt;                                   /* the switch position: PA7 << 1 | PC1 (BT 1, 2.4G 2, USB 3) */
    if (ms < 10000u) return;                  /* first 10 s after boot: never (USB + OTA always reachable) */
    if ((int32_t)(ms - next) < 0) return;
    next = ms + 100u;
    bt = (gpio_get_level(GPIO_PA7) ? 2 : 0) | (gpio_get_level(GPIO_PC1) ? 1 : 0);
    if (boot_bt < 0) { boot_bt = bt; return; }  /* reference: read the same way as every later read */
    if (bt == boot_bt) { same = 0; return; }
    if (++same < 5) return;
    same = 5;
    if (kb_cfg_save_pending() || lcd_anim_installing()) return;
    if (g_host_ms && ms - g_host_ms < 3000u) return;
    sys_reboot();
}

/* keys to the Bluetooth host: boot-style 6-key reports + consumer keys (NKRO is USB only) */
/* keys to the 2.4 GHz dongle: 6-key reports (type 0x24) and consumer keys (type 0x25); queued in rf24.c, resent
 * there until the dongle acks (NKRO over the air not yet) */
#define RF24_HOLD_MS 10u                      /* held keys are reported again this often: the dongle releases keys it
                                              * stops hearing about (no autorepeat otherwise, seen 2026-12-06) */
static void rf24_task(void)
{
    static uint8_t last_kb[8], last_bm[15], nk_boot[8], nk_bm[15];
    static uint16_t last_cons;
    static uint32_t last_ms;
    static uint8_t nk_pending;                /* 1 = 0x27 still to queue, 2 = then 0x24 too */
    uint32_t ms = now_ms();
    g_route_nkro = 0;
    g_clear_old = 0;
    if (!(kb_cfg_live()->kb_flags & KB_FLAG_6KRO)) {          /* NKRO (the default): bitmap + modifiers, as stock */
        uint8_t drop[8];
        while (kb_core_pop_keyboard(drop)) {}
        g_have_kb = 0;
        if (!nk_pending && kb_core_pop_nkro(g_nkro_rep)) {
            rf24_nkro_split(g_nkro_rep, nk_boot, nk_bm);
            nk_pending = (uint8_t)(memcmp(nk_boot, last_kb, 8) ? 2 : 1);
        }
        if ((nk_pending == 1 || nk_pending == 2) && rf24_push(0x27, nk_bm, 15) == 0) {
            memcpy(last_bm, nk_bm, 15);
            last_ms = ms;
            nk_pending--;
            if (nk_pending) nk_pending = 3;                   /* the 0x24 is next */
        }
        if (nk_pending == 3 && rf24_push(0x24, nk_boot, 8) == 0) {
            memcpy(last_kb, nk_boot, 8);
            nk_pending = 0;
        }
    } else {                                                   /* 6-key reports only */
        uint8_t drop[KB_NKRO_LEN];
        while (kb_core_pop_nkro(drop)) {}
        nk_pending = 0;
        memset(last_bm, 0, sizeof last_bm);
        if (!g_have_kb) g_have_kb = (uint8_t)kb_core_pop_keyboard(g_kb_rep);
        if (g_have_kb && rf24_push(0x24, g_kb_rep, 8) == 0) {
            g_have_kb = 0;
            memcpy(last_kb, g_kb_rep, 8);
            last_ms = ms;
        }
    }
    if (!g_have_cons) g_have_cons = (uint16_t)kb_core_pop_consumer(&g_cons);
    if (g_have_cons) {
        uint8_t c[2] = { (uint8_t)g_cons, (uint8_t)(g_cons >> 8) };
        if (rf24_push(0x25, c, 2) == 0) {
            g_have_cons = 0;
            last_cons = g_cons;
            last_ms = ms;
        }
    }
    if (!rf24_queued() && ms - last_ms >= RF24_HOLD_MS) {     /* something held, nothing new: say it again */
        int held = 0, bits = 0;
        for (int i = 0; i < 8; i++) held |= last_kb[i];
        for (int i = 0; i < 15; i++) bits |= last_bm[i];
        if (bits) rf24_push(0x27, last_bm, 15);
        if (held) rf24_push(0x24, last_kb, 8);
        if (last_cons) {
            uint8_t c[2] = { (uint8_t)last_cons, (uint8_t)(last_cons >> 8) };
            rf24_push(0x25, c, 2);
        }
        last_ms = ms;
    }
}

static void ble_task(void)
{
    uint8_t drop[KB_NKRO_LEN];
    while (kb_core_pop_nkro(drop)) {}
    g_route_nkro = 0;                        /* back on USB, kb_task starts its interfaces from scratch */
    g_clear_old = 0;
    if (!g_have_kb) g_have_kb = (uint8_t)kb_core_pop_keyboard(g_kb_rep);
    if (g_have_kb && ble_kb_send_keyboard(g_kb_rep) == 0) g_have_kb = 0;
    if (!g_have_cons) g_have_cons = (uint16_t)kb_core_pop_consumer(&g_cons);
    if (g_have_cons && ble_kb_send_consumer(g_cons) == 0) g_have_cons = 0;
}
#endif

static void kb_task(void)
{
    uint8_t cols[KB_COLS];

    kb_core_encoder(kb_scan_encoder(&g_b91_kb_gpio));
    if ((int32_t)(stimer_get_tick() - g_next_scan) >= 0) {
        g_next_scan = stimer_get_tick() + SYSTEM_TIMER_TICK_1MS;
        uint32_t s0 = stimer_get_tick(), s1, s2;
        kb_scan_matrix(&g_b91_kb_gpio, cols);
        s1 = stimer_get_tick();
        kb_core_scan(cols);
        s2 = stimer_get_tick();
        g_t_scan += s1 - s0;
        g_t_core += s2 - s1;
        kb_cfg_poll(++g_scan_ms);           /* Fn+Esc held 3 s: settings back to defaults */
    }

#if M87_BLE
    if (g_ble && ble_kb_passkey_active()) {  /* typing the host's pairing code: keys go to the code, nowhere else */
        static uint8_t prev[8];
        uint8_t r[8], drop[KB_NKRO_LEN];
        uint16_t c;
        while (kb_core_pop_nkro(drop)) {}
        while (kb_core_pop_consumer(&c)) {}
        while (kb_core_pop_keyboard(r)) {
            for (int i = 2; i < 8; i++) {
                if (r[i] && !memchr(&prev[2], r[i], 6)) ble_kb_passkey_key(r[i]);   /* newly pressed */
            }
            memcpy(prev, r, 8);
        }
        g_have_kb = 0;
        g_have_cons = 0;
        return;
    }
    if (g_rf24 && (rf24_linked() || !usb_dev_configured())) {   /* the dongle, unless only USB is answering */
        rf24_task();
        return;
    }
    if (g_ble && ble_kb_connected()) {       /* Bluetooth host first; USB still types when no host is connected */
        ble_task();
        return;
    }
#endif
    if (!usb_dev_configured()) {             /* nobody listening: don't replay stale keys later */
        kb_core_flush();
        g_have_kb = 0;
        g_have_nkro = 0;
        g_have_cons = 0;
        g_clear_old = 0;
        g_route_nkro = 0;                    /* next configuration starts on the boot interface, see below */
        return;
    }

    /* NKRO unless the host asked for boot protocol (BIOS) or the user turned it off. Both queues are filled
     * all the time; the one not in use is dropped, so a switch only has to bring each side to the newest state:
     * "all released" on the old interface, the current keys on the new one. */
    {
        uint8_t want = (uint8_t)(!(kb_cfg_live()->kb_flags & KB_FLAG_6KRO) && !usb_dev_boot_protocol());
        if (want != g_route_nkro) {
            g_route_nkro = want;
            g_clear_old = 1;
            g_have_kb = g_have_nkro = 0;
            while (kb_core_pop_keyboard(g_kb_rep)) {}
            while (kb_core_pop_nkro(g_nkro_rep)) {}
            if (want) { kb_core_current_nkro(g_nkro_rep); g_have_nkro = 1; }
            else { kb_core_current_keyboard(g_kb_rep); g_have_kb = 1; }
        }
    }
    if (g_clear_old) {
        static const uint8_t zero[KB_NKRO_LEN];
        if ((g_route_nkro ? usb_dev_send_keyboard(zero) : usb_dev_send_nkro(zero)) == 0) g_clear_old = 0;
    }
    if (g_route_nkro) {
        uint8_t drop[8];
        while (kb_core_pop_keyboard(drop)) {}
        if (!g_have_nkro) g_have_nkro = (uint8_t)kb_core_pop_nkro(g_nkro_rep);
        if (g_have_nkro && usb_dev_send_nkro(g_nkro_rep) == 0) g_have_nkro = 0;
    } else {
        uint8_t drop[KB_NKRO_LEN];
        while (kb_core_pop_nkro(drop)) {}
        if (!g_have_kb) g_have_kb = (uint8_t)kb_core_pop_keyboard(g_kb_rep);
        if (g_have_kb && usb_dev_send_keyboard(g_kb_rep) == 0) g_have_kb = 0;
    }
    if (!g_have_cons) g_have_cons = (uint16_t)kb_core_pop_consumer(&g_cons);
    if (g_have_cons && usb_dev_send_consumer(g_cons) == 0) g_have_cons = 0;
}

int main(void)
{
    int safe_mode;
#if M87_BLE
    int wd_reset, diag_loop = 0;
#endif

    sys_init(LDO_1P4_LDO_1P8, VBAT_MAX_VALUE_GREATER_THAN_3V6, INTERNAL_CAP_XTAL24M);
    gpio_set_up_down_res(GPIO_SWS, GPIO_PIN_PULLUP_1M);   /* SWS = PA7 (also the mode switch) */
#if M87_BLE
    ble_kb_calib();                /* the BLE SDK's copy of the same loader (0xFE000, read only) */
#else
    user_read_flash_value_calib();
#endif
    /* Same clocks as stock (its clock_init @ 0x5254: PLL 192, CCLK /4, HCLK /1, PCLK /2, MSPI /4). PCLK stays
     * 24 MHz, so the watchdog interval is unchanged; the system timer is a fixed 16 MHz and USB has its own
     * 48 MHz from the PLL. HCLK 48 MHz puts the LCD/flash HSPI at 24 MHz, stock's own rate (lcd_b91.c). */
    CCLK_48M_HCLK_48M_PCLK_24M;

    /* startup.S armed a 10 s hardware watchdog: keep it, so a hang resets us back into USB + OTA */
    wd_set_interval_ms(4000);
    wd_start();
    wd_clear();
    g_ms_tick = stimer_get_tick();

    ota_init(&g_b91_ota_hal);
    (void)ota_selftest();          /* result is reported in the version reply (bit 31) */
    wd_clear();

    dump_init(hal_b91_dump_hal());
    wd_clear();

    safe_mode = wd_get_status() ? 1 : 0;          /* last reset was a watchdog timeout */
    wd_clear_status();
#if M87_BLE
    wd_reset = safe_mode;
#endif
    if (!safe_mode) {
        safe_mode = kb_scan_esc_held(&g_b91_kb_gpio, ESC_SAMPLES);
    }
    wd_clear();

    g_safe_mode = safe_mode;
    kb_cfg_init(hal_b91_cfg_hal(), !safe_mode);   /* reads two flash headers; also in safe mode */
    usb_dev_init(on_out_report, !safe_mode);
    if (!safe_mode) usb_dev_set_via(via_report);  /* the VIA app (usevia.app): keymap and lighting */

    if (!safe_mode) {
        kb_scan_init(&g_b91_kb_gpio);
        kb_core_init(kb_cfg_live());
        g_next_scan = stimer_get_tick();
        wd_clear();
        rtc_init(rtc_b91_hal(), now_ms());    /* one clock-chip read, ~1.5 ms */
        lcd_start();                              /* after USB: a screen problem can't stop recovery */
        rgb_init(rgb_b91_init());                 /* LEDs off until the settings turn them on */
        rgb_preset_init(hal_b91_preset_hal());    /* reads two flash headers */
        {                                         /* start-up lighting: not after a deep-sleep wake if so set */
            const kb_rgb2_t *r2 = &kb_cfg_live()->rgb2;
            int woke = 0;
#if M87_BLE
            woke = (g_pm_status_info.mcu_status & MCU_STATUS_DEEP_BACK) != 0;
#endif
            if (r2->intro && !(woke && (r2->intro_flags & RGB_INTRO_NO_WAKE))) rgb_intro_start(now_ms(), intro_ms());
        }
#if M87_BLE
        wd_clear();
        {                                     /* last: USB + OTA are already up. Start-up log (0xF7000) only here, */
            int bt = mode_switch_bt();        /* never in safe mode and never before USB */
            ble_diag_boot(wd_reset, safe_mode, bt, g_sw_pa7, g_sw_pc1);
            wd_clear();
            ble_batt_init();                  /* battery level in every switch position (ble_batt.c) */
            if (bt) g_ble = (ble_kb_init() == 0);
            else if (g_sw_pa7 && !g_sw_pc1) g_rf24 = (rf24_init(hal_b91_pair_hal()) == 0);   /* 2.4G: stock's dongle pairing */
            usb_dev_set_in_hook(reply_hook);   /* Bluetooth replies, and replies caught for via_frame */
        }
        wd_clear();
#endif
    }

    for (;;) {
        uint32_t t0, t1, t2, t3;
        wd_clear();
        t0 = stimer_get_tick();
        usb_dev_poll();
        hal_b91_poll();
        t1 = stimer_get_tick();
        g_t_usb += t1 - t0;
        g_loops++;
        if (!safe_mode) {
#if M87_BLE
            mode_switch_poll(now_ms());
            ble_batt_poll();
            if (g_rf24) {
                uint8_t via[32];
                rf24_poll();                             /* at most one send attempt (<= 2 ms) per ms */
                if (rf24_tunnel_take(via)) {             /* the VIA app through the dongle (stock: VIA task) */
                    g_host_ms = now_ms() | 1u;           /* a host session: no idle sleep under it */
                    via_report(via);                     /* VIA, or a settings command in pieces */
                    rf24_tunnel_reply(via);
                }
            }
            if (g_ble) {
                ble_kb_poll();
                ble_commands();
                if (diag_loop < 3) {                     /* start-up log: first pass, 1 s, 10 s */
                    uint32_t up = now_ms();
                    if (diag_loop == 0) { ble_diag_step(DIAG_LOOP1); diag_loop = 1; }
                    else if (diag_loop == 1 && up >= 1000u) { ble_diag_step(DIAG_LOOP_1S); diag_loop = 2; }
                    else if (diag_loop == 2 && up >= 10000u) { ble_diag_step(DIAG_LOOP_10S); diag_loop = 3; }
                }
            }
#endif
            kb_task();
            t2 = stimer_get_tick();
            lcd_poll();
            t3 = stimer_get_tick();
            g_t_kb += t2 - t1;
            g_t_lcd += t3 - t2;
            if (t3 - t2 > g_t_lcd_max) g_t_lcd_max = t3 - t2;
            g_lcd_calls++;
            {
                static uint32_t rgb_ms;                  /* once per millisecond: frames are 20 ms apart anyway, and */
                uint32_t ms = now_ms();                  /* the keys are scanned once per ms; the other passes cost */
                if (ms != rgb_ms) {                      /* only this check (was ~13 us each, flash fetches) */
                    int key;
                    rgb_ms = ms;
                    while (kb_core_pop_press(&key)) rgb_press(key, ms);   /* reactive / ripple */
                    rgb_task(ms, &kb_cfg_live()->rgb, &kb_cfg_live()->rgb2);
                }
            }
            t2 = stimer_get_tick();
            g_t_rgb += t2 - t3;
            if (t2 - t3 > g_t_rgb_max) g_t_rgb_max = t2 - t3;
        }
        if (((const volatile char *)m87_marker)[0] != 'M') {  /* keeps the marker through LTO/gc */
            for (;;) {
            }
        }
    }
    return 0;
}
