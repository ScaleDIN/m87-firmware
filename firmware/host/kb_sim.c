/* Host simulator for kb_scan + kb_core: a fake B91 GPIO block wired like the M87 matrix.
 * Built as a DLL (firmware/host/build_sim.sh) and driven from Python (test_kb.py).
 *
 * Model
 *  - Per pin: GPIO function, output enable, output level, input enable, pull-up.
 *  - Columns 0..7 are direct pins; columns 8..14 are outputs of a 74HC138 on PB5/PB4/PB3
 *    (active only while all three are outputs; output 7 unused = idle).
 *  - Rows PE0, PD2..PD6: low when a pressed key connects them to a column that is low.
 *  - PC4: a separate switch to ground (stock reads it with column 14). PD7/PC7: encoder A/B.
 * Recorded errors (tests assert all zero)
 *  - forbidden: a call reached the GPIO layer with a pin outside the allow-list (the scan guard failed)
 *  - contention: a pressed key joined a row driven high to a column driven low
 *  - floating: an input read from a pin with input or pull-up off and nothing pulling it low
 *  - settle: rows read less than KB_SETTLE_US after the selected column changed */
#include <stdint.h>
#include <string.h>
#include <stddef.h>

#include "../src/kb_core.h"
#include "../src/kb_scan.h"
#include "../src/kb_cfg.h"
#include "../src/via.h"

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

typedef struct { uint8_t func, oe, out, ie, pu; } port_t;
static port_t port[5];
static uint8_t touched[5];                 /* every pin any call ever named */
static uint8_t keys[7 * KB_COLS];          /* rows 0..5 matrix; row 6 only col 14 (PC4) used */
static uint8_t enc_state;                  /* bit0 = A (PD7) low, bit1 = B (PC7) low */
static uint32_t now_us, t_col_change;
static uint16_t last_lowset;
static int forbidden, contention, floating, settle, n_calls;
static int n_access, snapped;            /* register accesses (a snap = 10); put before any snap = forbidden */

/* independent copy of the allow-list, so a bug in kb_scan's copy shows up here */
static const uint8_t sim_allow[5] = {0x01, 0x3F, 0x90, 0xFC, 0xF1};

static int sim_ok(uint16_t pins)
{
    unsigned p = pins >> 8, b = pins & 0xFFu;
    n_calls++;
    if (p >= 5 || !b || (b & ~sim_allow[p])) { forbidden++; return 0; }
    touched[p] |= (uint8_t)b;
    return 1;
}

static int driven(int p, int bit, int level)    /* pin is an output driving that level */
{
    port_t *q = &port[p];
    return (q->func >> bit & 1) && (q->oe >> bit & 1) && ((q->out >> bit & 1) == level);
}

/* bit c = column c is low */
static uint16_t col_lowset(void)
{
    static const struct { uint8_t p, bit; } direct[8] = {{4, 4}, {4, 5}, {4, 6}, {4, 7}, {0, 0}, {1, 0}, {1, 1}, {1, 2}};
    uint16_t s = 0;
    for (int c = 0; c < 8; c++) {
        if (driven(direct[c].p, direct[c].bit, 0)) s |= (uint16_t)(1u << c);
    }
    port_t *b = &port[1];
    if ((b->func & 0x38) == 0x38 && (b->oe & 0x38) == 0x38) {
        unsigned code = (b->out >> 3) & 7u;          /* PB5 PB4 PB3 -> C B A */
        for (int c = 8; c < KB_COLS; c++) {
            if (kb_col_code[c] == code && code != 7) s |= (uint16_t)(1u << c);
        }
    }
    return s;
}

static int row_of(int p, int bit)              /* -1 if not a matrix row */
{
    if (p == 4 && bit == 0) return 0;
    if (p == 3 && bit >= 2 && bit <= 6) return bit - 1;
    return -1;
}

static void after_change(void)
{
    uint16_t low = col_lowset();
    if (low != last_lowset) { last_lowset = low; t_col_change = now_us; }
    for (int r = 0; r < 6; r++) {
        int p = r == 0 ? 4 : 3, bit = r == 0 ? 0 : r + 1;
        if (!driven(p, bit, 1)) continue;
        for (int c = 0; c < KB_COLS; c++) {
            if (keys[r * KB_COLS + c] && (low >> c & 1)) contention++;
        }
    }
}

static int pin_low(int p, int bit)             /* external circuit pulls the pin low */
{
    int r = row_of(p, bit);
    if (r >= 0) {
        uint16_t low = col_lowset();
        for (int c = 0; c < KB_COLS; c++) {
            if (keys[r * KB_COLS + c] && (low >> c & 1)) return 1;
        }
        return 0;
    }
    if (p == 2 && bit == 4) return keys[KB_IDX_PC4];
    if (p == 3 && bit == 7) return enc_state & 1;
    if (p == 2 && bit == 7) return (enc_state >> 1) & 1;
    return 0;
}

/* ---------------------------------------------------------------- kb_gpio_t */
static void s_input_pullup(uint16_t pins)
{
    if (!sim_ok(pins)) return;
    port_t *q = &port[pins >> 8];
    uint8_t b = (uint8_t)pins;
    q->func |= b; q->oe &= (uint8_t)~b; q->ie |= b; q->pu |= b;
    after_change();
}

static void s_output(uint16_t pins, int high)
{
    if (!sim_ok(pins)) return;
    port_t *q = &port[pins >> 8];
    uint8_t b = (uint8_t)pins;
    q->func |= b;
    q->out = high ? (uint8_t)(q->out | b) : (uint8_t)(q->out & ~b);
    q->oe |= b;
    after_change();
}

static void s_dir(uint16_t pins, int output)
{
    if (!sim_ok(pins)) return;
    port_t *q = &port[pins >> 8];
    uint8_t b = (uint8_t)pins;
    q->oe = output ? (uint8_t)(q->oe | b) : (uint8_t)(q->oe & ~b);
    after_change();
}

static void s_level(uint16_t pins, int high)
{
    if (!sim_ok(pins)) return;
    port_t *q = &port[pins >> 8];
    uint8_t b = (uint8_t)pins;
    q->out = high ? (uint8_t)(q->out | b) : (uint8_t)(q->out & ~b);
    after_change();
}

static uint8_t s_in(uint16_t pins)
{
    if (!sim_ok(pins)) return (uint8_t)pins;
    n_access++;
    int p = pins >> 8;
    port_t *q = &port[p];
    uint8_t v = 0;
    int reads_row = 0;
    for (int bit = 0; bit < 8; bit++) {
        if (!(pins >> bit & 1)) continue;
        int lvl;
        if (q->oe >> bit & 1) {
            lvl = q->out >> bit & 1;
        } else if (pin_low(p, bit)) {
            lvl = 0;
        } else {
            if (!(q->ie >> bit & 1) || !(q->pu >> bit & 1) || !(q->func >> bit & 1)) floating++;
            lvl = 1;
        }
        if (row_of(p, bit) >= 0) reads_row = 1;
        v |= (uint8_t)(lvl << bit);
    }
    if (reads_row && last_lowset && now_us - t_col_change < KB_SETTLE_US) settle++;
    return v;
}

static void s_delay_us(uint32_t us) { now_us += us; }

/* whole-port writes: only the allowed bits change (independent check: a value with any other bit set, or a
 * write before snap, is "forbidden"); each defines the state of every allowed pin of that port */
static void s_snap(void) { snapped = 1; n_access += 10; }

static int put_ok(unsigned p, uint8_t v)
{
    n_calls++;
    n_access++;
    if (!snapped || p >= 5 || (v & ~sim_allow[p])) { forbidden++; return 0; }
    touched[p] |= sim_allow[p];
    port[p].func |= sim_allow[p];              /* kb_scan_init made them GPIOs; a put never changes function */
    return 1;
}

static void s_put_out(unsigned p, uint8_t v)
{
    if (!put_ok(p, v)) return;
    port[p].out = (uint8_t)((port[p].out & ~sim_allow[p]) | v);
    after_change();
}

static void s_put_oe(unsigned p, uint8_t v)
{
    if (!put_ok(p, v)) return;
    port[p].oe = (uint8_t)((port[p].oe & ~sim_allow[p]) | v);
    after_change();
}

static const kb_gpio_t g = {s_input_pullup, s_output, s_dir, s_level, s_in, s_delay_us, s_snap, s_put_out, s_put_oe};

/* ---------------------------------------------------------------- exports */
EXPORT void sim_reset(void)
{
    memset(port, 0, sizeof port);
    memset(touched, 0, sizeof touched);
    memset(keys, 0, sizeof keys);
    enc_state = 0;
    now_us = t_col_change = 0;
    last_lowset = 0;
    forbidden = contention = floating = settle = n_calls = 0;
    n_access = snapped = 0;
}

/* ---------------------------------------------------------------- settings flash (0xE0000-0xE1FFF)
 * NOR model: erase sets 0xFF, program can only clear bits. Anything outside the two sectors is a
 * violation. fail_program_at: the Nth program call (counting from 1) programs only half its bytes
 * and reports success (a power cut / silent failure); fail_erase: erase returns an error. */
#define CFG_FLASH 0x2000u
static uint8_t cflash[CFG_FLASH];
static int cfg_violations, cfg_erases, cfg_programs, fail_program_at, fail_erase;
static uint8_t cfg_out[64][64];
static int cfg_out_n;

static void c_read(uint32_t a, uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t x = a + i;
        b[i] = (x >= KB_CFG_BASE && x < KB_CFG_BASE + CFG_FLASH) ? cflash[x - KB_CFG_BASE] : 0xFF;
    }
}
static int c_erase(uint32_t a)
{
    if (a < KB_CFG_BASE || a >= KB_CFG_BASE + CFG_FLASH || (a & 0xFFF)) { cfg_violations++; return -1; }
    cfg_erases++;
    if (fail_erase) return -1;
    memset(cflash + (a - KB_CFG_BASE), 0xFF, 0x1000);
    return 0;
}
static int c_program(uint32_t a, const uint8_t *b, uint32_t n)
{
    if (a < KB_CFG_BASE || a + n > KB_CFG_BASE + CFG_FLASH || ((a & 0xFF) + n) > 0x100) { cfg_violations++; return -1; }
    if (++cfg_programs == fail_program_at) n /= 2;
    for (uint32_t i = 0; i < n; i++) cflash[a - KB_CFG_BASE + i] &= b[i];
    return 0;
}
static void c_send(const uint8_t rep[64])
{
    if (cfg_out_n < 64) memcpy(cfg_out[cfg_out_n++], rep, 64);
}
static const kb_cfg_hal_t ch = {c_read, c_erase, c_program, c_send};

EXPORT void sim_flash_wipe(void) { cfg_out_n = 0; memset(cflash, 0xFF, sizeof cflash); cfg_violations = cfg_erases = cfg_programs = 0; fail_program_at = 0; fail_erase = 0; }
EXPORT void sim_flash_get(uint8_t *out) { memcpy(out, cflash, sizeof cflash); }
EXPORT void sim_flash_set(const uint8_t *in) { memcpy(cflash, in, sizeof cflash); }
EXPORT void sim_flash_fail(int program_at, int erase) { fail_program_at = program_at; fail_erase = erase; cfg_programs = 0; }
EXPORT void sim_flash_stats(int out[3]) { out[0] = cfg_violations; out[1] = cfg_erases; out[2] = cfg_programs; }
EXPORT void sim_cfg_init(int keyboard) { kb_cfg_init(&ch, keyboard); }
EXPORT int  sim_cfg_report(const uint8_t *rep, int len) { return kb_cfg_handle_report(rep, (uint32_t)len); }
EXPORT int  sim_cfg_pop(uint8_t *out)
{
    if (!cfg_out_n) return 0;
    memcpy(out, cfg_out[0], 64);
    memmove(cfg_out[0], cfg_out[1], (size_t)(--cfg_out_n) * 64);
    return 1;
}
EXPORT void sim_cfg_poll(int ms) { kb_cfg_poll((uint32_t)ms); }
EXPORT int  sim_cfg_source(void) { return kb_cfg_source(); }
EXPORT int  sim_cfg_seq(void) { return (int)kb_cfg_seq(); }
EXPORT int  sim_settings_size(void) { return (int)sizeof(kb_settings_t); }
EXPORT void sim_live(uint8_t *out) { memcpy(out, kb_cfg_live(), sizeof(kb_settings_t)); }
EXPORT int  sim_code_known(int c) { return kb_code_known((uint16_t)c); }
EXPORT void sim_via(uint8_t rep[32], uint32_t now) { via_handle(rep, now); }
EXPORT int  sim_via_to_wire(int code, int layer) { return via_to_wire((uint16_t)code, layer); }
EXPORT int  sim_via_from_wire(int wire, int layer) { uint16_t c; return via_from_wire((uint16_t)wire, layer, &c) ? c : -1; }

EXPORT void sim_set_kb_flags(int f) { kb_cfg_set_kb_flags((uint8_t)f, 0); }
EXPORT void sim_kb_init(void) { kb_cfg_init(&ch, 1); kb_scan_init(&g); kb_core_init(kb_cfg_live()); }
EXPORT void sim_set_key(int idx, int down) { if (idx >= 0 && idx < 7 * KB_COLS) keys[idx] = (uint8_t)(down != 0); }
EXPORT void sim_set_encoder(int state) { enc_state = (uint8_t)(state & 3); }

EXPORT void sim_scan_raw(uint8_t cols[KB_COLS]) { kb_scan_matrix(&g, cols); }
EXPORT void sim_scan(void)                       /* one 1 ms tick: matrix + encoder, as main.c */
{
    uint8_t cols[KB_COLS];
    kb_core_encoder(kb_scan_encoder(&g));
    kb_scan_matrix(&g, cols);
    kb_core_scan(cols);
    now_us += 1000;
}
EXPORT void sim_poll_encoder(void) { kb_core_encoder(kb_scan_encoder(&g)); }
EXPORT int  sim_read_encoder(void) { return kb_scan_encoder(&g); }
EXPORT int  sim_esc_held(int n) { return kb_scan_esc_held(&g, n); }

EXPORT int sim_pop_keyboard(uint8_t rep[8]) { return kb_core_pop_keyboard(rep); }
EXPORT int sim_pop_nkro(uint8_t rep[KB_NKRO_LEN]) { return kb_core_pop_nkro(rep); }
EXPORT void sim_current(uint8_t boot[8], uint8_t nkro[KB_NKRO_LEN]) { kb_core_current_keyboard(boot); kb_core_current_nkro(nkro); }
EXPORT int sim_pop_consumer(void)            /* -1 = queue empty */
{
    uint16_t u;
    return kb_core_pop_consumer(&u) ? u : -1;
}
EXPORT void sim_flush(void) { kb_core_flush(); }
EXPORT int sim_key_down(int idx) { return kb_core_key_down(idx); }
EXPORT int sim_fn_active(void) { return kb_core_fn_active(); }
EXPORT int sim_consumer_usage(int code) { return kb_consumer_usage((uint16_t)code); }
EXPORT int sim_safe_mode_decide(const uint8_t *s, int n) { return kb_safe_mode_decide(s, n); }
EXPORT int sim_pin_allowed(int pins) { return kb_pin_allowed((uint16_t)pins); }
EXPORT int sim_keymap(int layer, int idx) { return kb_default_keymap[layer][idx]; }
EXPORT int sim_pop_vendor(void) { uint16_t c; return kb_core_pop_vendor(&c) ? c : -1; }
EXPORT void sim_cfg_set_lcd_page(int page, int ms) { kb_cfg_set_lcd_page((uint8_t)page, (uint32_t)ms); }
EXPORT int sim_col_code(int c) { return kb_col_code[c]; }

/* errors[0..5] = forbidden, contention, floating, settle, kb_scan_violations, calls */
EXPORT void sim_errors(int out[6])
{
    out[0] = forbidden; out[1] = contention; out[2] = floating; out[3] = settle;
    out[4] = kb_scan_violations(); out[5] = n_calls;
}
EXPORT void sim_touched(uint8_t out[5]) { memcpy(out, touched, 5); }
EXPORT int sim_accesses(void) { return n_access; }
EXPORT int  sim_port_state(int p, int field)   /* 0 func 1 oe 2 out 3 ie 4 pu */
{
    const uint8_t *f = &port[p].func;
    return f[field];
}

/* ---------------------------------------------------------------- PCF8563 model on a bit-banged I2C bus (rtc.c)
 * Wire level: SDA = master released AND chip released. START / STOP detected while SCL is high; the chip samples
 * on SCL rising, changes its SDA on SCL falling, ACKs its address (0x51) and every written byte, auto-increments
 * the register pointer. Errors counted: the master changing SDA while SCL is high outside START / STOP. */
#include "../src/rtc.h"

static uint8_t pcf[16], pcf_present;
static int scl_line = 1, sda_master = 1, sda_chip = 1;
static enum { P_IDLE, P_RX, P_ACK, P_TX, P_TXACK } pst;
static int p_bits, p_addr_phase, p_rw, p_first, p_mack;
static uint8_t p_shift, p_ptr;
static uint32_t rtc_us, rtc_starts, rtc_glitch;

static int sda_line(void) { return sda_master && sda_chip; }

static void p_load(void)
{
    p_shift = pcf[p_ptr & 15];
    p_ptr = (uint8_t)((p_ptr + 1) & 15);
    p_bits = 0;
    sda_chip = (p_shift >> 7) & 1;
}

static void r_scl(int high)
{
    int was = scl_line;
    scl_line = high ? 1 : 0;
    if (!was && scl_line) {                                 /* rising: sample */
        if (pst == P_RX) {
            p_shift = (uint8_t)(p_shift << 1 | sda_line());
            p_bits++;
        } else if (pst == P_TXACK) {
            p_mack = !sda_line();
        }
    } else if (was && !scl_line) {                          /* falling: the chip moves */
        if (pst == P_RX && p_bits == 8) {
            if (p_addr_phase) {
                p_addr_phase = 0;
                if (!pcf_present || (p_shift >> 1) != 0x51) { pst = P_IDLE; return; }   /* NAK */
                p_rw = p_shift & 1;
                p_first = 1;
            } else if (p_first) {
                p_ptr = p_shift & 15;
                p_first = 0;
            } else {
                pcf[p_ptr & 15] = p_shift;
                p_ptr = (uint8_t)((p_ptr + 1) & 15);
            }
            pst = P_ACK;
            sda_chip = 0;
        } else if (pst == P_ACK) {
            sda_chip = 1;
            if (p_rw) { pst = P_TX; p_load(); }
            else { pst = P_RX; p_bits = 0; p_shift = 0; }
        } else if (pst == P_TX) {
            if (++p_bits == 8) { sda_chip = 1; pst = P_TXACK; }
            else sda_chip = (p_shift >> (7 - p_bits)) & 1;
        } else if (pst == P_TXACK) {
            if (p_mack) { pst = P_TX; p_load(); }
            else { pst = P_IDLE; sda_chip = 1; }
        }
    }
}

static void r_sda(int release)
{
    int before = sda_line();
    sda_master = release ? 1 : 0;
    if (scl_line && before != sda_line()) {
        if (!sda_line()) {                                  /* START (or repeated START) */
            pst = P_RX; p_bits = 0; p_shift = 0; p_addr_phase = 1; sda_chip = 1; rtc_starts++;
        } else if (pst == P_IDLE || pst == P_RX || pst == P_TXACK || pst == P_TX) {
            pst = P_IDLE; sda_chip = 1;                     /* STOP */
        } else {
            rtc_glitch++;
        }
    }
}

static int r_sda_in(void) { return sda_line(); }
static void r_delay(uint32_t us) { rtc_us += us; }
static const rtc_hal_t rhal = {r_scl, r_sda, r_sda_in, r_delay, c_send};

EXPORT void sim_rtc_setup(int present, const uint8_t regs[16])
{
    pcf_present = (uint8_t)present;
    memcpy(pcf, regs, 16);
    scl_line = sda_master = sda_chip = 1;
    pst = P_IDLE;
    rtc_us = rtc_starts = rtc_glitch = 0;
}
EXPORT void sim_rtc_regs(uint8_t out[16]) { memcpy(out, pcf, 16); }
EXPORT void sim_rtc_init(uint32_t now) { rtc_init(&rhal, now); }
EXPORT void sim_rtc_poll(uint32_t now, int idle) { rtc_poll(now, idle); }
/* out: sec min hour day wday month year */
EXPORT int sim_rtc_now(uint32_t now, uint8_t out[7])
{
    rtc_time_t t;
    int ok = rtc_now(now, &t);
    out[0] = t.sec; out[1] = t.min; out[2] = t.hour; out[3] = t.day; out[4] = t.wday; out[5] = t.month; out[6] = t.year;
    return ok;
}
EXPORT int sim_rtc_report(const uint8_t *rep, int len, uint32_t now) { return rtc_handle_report(rep, (uint32_t)len, now); }
/* out: bus time in us, START count, SDA changes while SCL high outside START / STOP */
EXPORT void sim_rtc_bus(uint32_t out[3]) { out[0] = rtc_us; out[1] = rtc_starts; out[2] = rtc_glitch; }
EXPORT void sim_rtc_add(const uint8_t in[7], uint32_t s, uint8_t out[7], uint32_t *days)
{
    rtc_time_t t = {in[0], in[1], in[2], in[3], in[4], in[5], in[6]};
    rtc_add_seconds(&t, s);
    out[0] = t.sec; out[1] = t.min; out[2] = t.hour; out[3] = t.day; out[4] = t.wday; out[5] = t.month; out[6] = t.year;
    *days = rtc_days(&t);
}

/* ---------------------------------------------------------------- RGB (rgb_core.c) on a fake LED port
 * Records the supply switch and every frame sent; busy stays set for sim_rgb_busy_ms after a send. */
#include "../src/rgb_core.h"
static int rgb_power_on, rgb_power_changes, rgb_sends, rgb_send_while_off, rgb_send_while_busy, rgb_bad_len;
static uint32_t rgb_now, rgb_busy_until, rgb_busy_ms, rgb_power_at;
static uint8_t rgb_last[RGB_BYTES];
static void f_power(int on) { if (on != rgb_power_on) rgb_power_changes++; rgb_power_on = on; rgb_power_at = rgb_now; }
static int f_busy(void) { return rgb_now < rgb_busy_until; }
static void f_send(const uint8_t *b, uint32_t n)
{
    if (!rgb_power_on) rgb_send_while_off++;
    if (f_busy()) rgb_send_while_busy++;
    if (n != RGB_BYTES) rgb_bad_len++;
    memcpy(rgb_last, b, RGB_BYTES);
    rgb_sends++;
    rgb_busy_until = rgb_now + rgb_busy_ms;
}
static const rgb_port_t rport = {f_power, f_send, f_busy};
EXPORT void sim_rgb_init(int busy_ms)
{
    rgb_power_on = rgb_power_changes = rgb_sends = rgb_send_while_off = rgb_send_while_busy = rgb_bad_len = 0;
    rgb_now = rgb_busy_until = 0;
    rgb_busy_ms = (uint32_t)busy_ms;
    memset(rgb_last, 0, sizeof rgb_last);
    rgb_init(&rport);
}
/* r: kb_rgb_t (25 bytes) followed by kb_rgb2_t (64 bytes) */
static void split(const uint8_t *r, kb_rgb_t *x, kb_rgb2_t *y) { memcpy(x, r, sizeof *x); memcpy(y, r + sizeof *x, sizeof *y); }
EXPORT void sim_rgb_task(uint32_t ms, const uint8_t *r) { kb_rgb_t x; kb_rgb2_t y; split(r, &x, &y); rgb_now = ms; rgb_task(ms, &x, &y); }
EXPORT void sim_rgb_state(int out[7])
{
    out[0] = rgb_power_on; out[1] = rgb_power_changes; out[2] = rgb_sends; out[3] = rgb_send_while_off;
    out[4] = rgb_send_while_busy; out[5] = rgb_bad_len; out[6] = (int)rgb_last_ma();
}
EXPORT void sim_rgb_last(uint8_t out[RGB_BYTES]) { memcpy(out, rgb_last, RGB_BYTES); }
EXPORT void sim_rgb_render(const uint8_t *r, uint32_t ms, uint8_t px[RGB_LEDS * 3])
{
    kb_rgb_t x;
    kb_rgb2_t y;
    split(r, &x, &y);
    rgb_render(&x, &y, ms, (uint8_t (*)[3])px);
}
EXPORT void sim_rgb_frame(const uint8_t *r, uint32_t ms, uint8_t px[RGB_LEDS * 3])
{
    kb_rgb_t x;
    kb_rgb2_t y;
    split(r, &x, &y);
    rgb_frame(&x, &y, ms, (uint8_t (*)[3])px);
}
EXPORT void sim_rgb_intro_start(uint32_t ms, uint32_t len) { rgb_intro_start(ms, len); }
EXPORT int sim_rgb_intro_playing(void) { return rgb_intro_playing(); }
EXPORT int sim_rgb_cap(uint8_t px[RGB_LEDS * 3], int power) { return (int)rgb_cap((uint8_t (*)[3])px, (uint8_t)power); }
EXPORT void sim_rgb_encode(const uint8_t px[RGB_LEDS * 3], uint8_t out[RGB_BYTES]) { rgb_encode((const uint8_t (*)[3])px, out); }
EXPORT void sim_rgb_hsv(int h, int s, int v, uint8_t out[3]) { rgb_hsv((uint8_t)h, (uint8_t)s, (uint8_t)v, out); }
EXPORT int sim_rgb_key(uint8_t *r, int code) { kb_rgb_t x; int c; memcpy(&x, r, sizeof x); c = rgb_key(&x, (uint16_t)code); memcpy(r, &x, sizeof x); return c; }
EXPORT int sim_rgb_check(const uint8_t *r) { kb_rgb_t x; memcpy(&x, r, sizeof x); return rgb_check(&x); }
EXPORT void sim_rgb_defaults(uint8_t *r) { kb_rgb_t x; rgb_defaults(&x); memcpy(r, &x, sizeof x); }
EXPORT void sim_cfg_set_rgb(const uint8_t *r, int ms) { kb_rgb_t x; memcpy(&x, r, sizeof x); kb_cfg_set_rgb(&x, 0, (uint32_t)ms); }
EXPORT void sim_cfg_set_rgb2(const uint8_t *r, int ms) { kb_rgb_t x; kb_rgb2_t y; split(r, &x, &y); kb_cfg_set_rgb(&x, &y, (uint32_t)ms); }
EXPORT void sim_rgb2_defaults(const uint8_t *r, uint8_t *out) { kb_rgb_t x; kb_rgb2_t y; memcpy(&x, r, sizeof x); rgb2_defaults(&y, &x); memcpy(out, &y, sizeof y); }
EXPORT int sim_rgb2_check(const uint8_t *r2) { kb_rgb2_t y; memcpy(&y, r2, sizeof y); return rgb2_check(&y); }
EXPORT int sim_rgb_offset(void) { return (int)offsetof(kb_settings_t, rgb); }
EXPORT int sim_rgb_test(int led, uint32_t ms) { rgb_now = ms; return rgb_test(led, ms); }
EXPORT void sim_rgb_indicator(int led, const uint8_t c[3]) { rgb_indicator(led, c); }
EXPORT int sim_rgb_size(void) { return (int)sizeof(kb_rgb_t); }

/* ---------------------------------------------------------------- RGB presets (rgb_preset.c), 0xE2000-0xE3FFF
 * Its own NOR model and its own guard check, independent of the settings flash above. */
#include "../src/rgb_preset.h"
static uint8_t pflash[0x2000];
static int pre_violations, pre_erases, pre_out_n;
static uint8_t pre_out[4][64];
static void p_read(uint32_t a, uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) { uint32_t x = a + i; b[i] = (x >= 0xE2000u && x < 0xE4000u) ? pflash[x - 0xE2000u] : 0xFF; }
}
static int p_erase(uint32_t a)
{
    if (a < 0xE2000u || a >= 0xE4000u || (a & 0xFFF)) { pre_violations++; return -1; }
    memset(pflash + (a - 0xE2000u), 0xFF, 0x1000); pre_erases++; return 0;
}
static int p_program(uint32_t a, const uint8_t *b, uint32_t n)
{
    if (a < 0xE2000u || a + n > 0xE4000u || ((a & 0xFF) + n) > 0x100) { pre_violations++; return -1; }
    for (uint32_t i = 0; i < n; i++) pflash[a - 0xE2000u + i] &= b[i];
    return 0;
}
static void p_send(const uint8_t rep[64]) { if (pre_out_n < 4) memcpy(pre_out[pre_out_n++], rep, 64); }
static const kb_cfg_hal_t phal = {p_read, p_erase, p_program, p_send};
EXPORT void sim_pre_wipe(void) { memset(pflash, 0xFF, sizeof pflash); pre_violations = pre_erases = pre_out_n = 0; }
EXPORT void sim_pre_init(void) { rgb_preset_init(&phal); }
EXPORT void sim_pre_flash(uint8_t *out) { memcpy(out, pflash, sizeof pflash); }
EXPORT void sim_pre_stats(int out[3]) { out[0] = pre_violations; out[1] = pre_erases; out[2] = rgb_preset_source(); }
EXPORT int sim_pre_report(const uint8_t *rep, int len, uint8_t out[64])
{
    int h;
    pre_out_n = 0;
    h = rgb_preset_handle_report(rep, (uint32_t)len);
    if (pre_out_n) memcpy(out, pre_out[0], 64);
    return h ? pre_out_n : -1;
}
EXPORT int sim_pre_apply(int slot, uint8_t *r) { kb_rgb_t x; kb_rgb2_t y; int u; split(r, &x, &y); u = rgb_preset_apply(slot, &x, &y); memcpy(r, &x, sizeof x); memcpy(r + sizeof x, &y, sizeof y); return u; }
EXPORT int sim_pre_step(int cur, int dir) { return rgb_preset_step(cur, dir); }
EXPORT void sim_rgb_press(int key, uint32_t ms) { rgb_press(key, ms); }
EXPORT int sim_pop_press(void) { int i; return kb_core_pop_press(&i) ? i : -1; }
EXPORT void sim_pre_set(const uint8_t *in) { memcpy(pflash, in, sizeof pflash); }
