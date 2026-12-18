/* kb_scan.c - matrix and encoder sequencing for the M87 (stock scan @ ILM 0x313C, HARDWARE_MAP.md).
 *
 * Per column: all columns idle (direct columns high, decoder 111), rows briefly driven high
 * (precharge, like stock), rows back to inputs with pull-ups, then the one column is driven low
 * and the rows are read (active-low). Unlike stock, the column is only pulled low after the rows
 * are inputs again, so a pressed key never shorts a row driven high to a column driven low.
 *
 * v0.6.1: the scan writes whole ports (kb_gpio_t put_out / put_oe) from the constant port images below
 * instead of read-modify-writing pin by pin: per column 4 output-enable writes (precharge on/off), 1 write
 * to select the column, the row reads, 1 write back to idle. Every pin the matrix owns gets a defined
 * state on each write; the values are checked against the allow-list once (scan_plan_ok). */
#include "kb_scan.h"

const uint16_t kb_col_direct[8] = {
    KB_PE | 0x10u, KB_PE | 0x20u, KB_PE | 0x40u, KB_PE | 0x80u,   /* PE4 PE5 PE6 PE7 */
    KB_PA | 0x01u, KB_PB | 0x01u, KB_PB | 0x02u, KB_PB | 0x04u,   /* PA0 PB0 PB1 PB2 */
};
/* (PB5 PB4 PB3) for columns 8..14; 7 (111) is the idle code. Entries 0..7 unused. */
const uint8_t kb_col_code[KB_COLS] = {7, 7, 7, 7, 7, 7, 7, 7, 5, 3, 0, 4, 2, 6, 1};

#define IDLE_CODE 7u

static const uint16_t allow[5] = {
    /* PA */ 0x01u,                       /* PA0 */
    /* PB */ 0x3Fu,                       /* PB0-PB2, PB3-PB5 */
    /* PC */ 0x90u,                       /* PC4, PC7 */
    /* PD */ 0xFCu,                       /* PD2-PD6, PD7 */
    /* PE */ 0xF1u,                       /* PE0, PE4-PE7 */
};
static int violations;

int kb_pin_allowed(uint16_t pins)
{
    unsigned port = pins >> 8, bits = pins & 0xFFu;
    return port < 5 && bits && (bits & ~allow[port]) == 0;
}

int kb_scan_violations(void) { return violations; }

/* guarded wrappers: nothing reaches the GPIO layer unless it is on the allow-list */
static int ok(uint16_t pins)
{
    if (kb_pin_allowed(pins)) return 1;
    violations++;
    return 0;
}
static void g_input_pullup(const kb_gpio_t *g, uint16_t p) { if (ok(p)) g->input_pullup(p); }
static void g_output(const kb_gpio_t *g, uint16_t p, int h) { if (ok(p)) g->output(p, h); }
static void g_dir(const kb_gpio_t *g, uint16_t p, int o)    { if (ok(p)) g->dir(p, o); }
static void g_level(const kb_gpio_t *g, uint16_t p, int h)  { if (ok(p)) g->level(p, h); }
static uint8_t g_in(const kb_gpio_t *g, uint16_t p)         { return ok(p) ? (uint8_t)(g->in(p) & p) : (uint8_t)(p & 0xFF); }

static uint16_t dec_mask(uint8_t code)   /* PB pins that are 1 in a (PB5 PB4 PB3) code */
{
    return (uint16_t)(KB_PB | ((code & 4u) ? 0x20u : 0) | ((code & 2u) ? 0x10u : 0) | ((code & 1u) ? 0x08u : 0));
}

static void columns_idle(const kb_gpio_t *g)
{
    g_level(g, KB_PE | 0xF0u, 1);
    g_level(g, KB_PA | 0x01u, 1);
    g_level(g, KB_PB | 0x07u, 1);
    g_level(g, KB_DEC_PINS, 1);
}

static void columns_setup(const kb_gpio_t *g)
{
    g_output(g, KB_PE | 0xF0u, 1);
    g_output(g, KB_PA | 0x01u, 1);
    g_output(g, KB_PB | 0x07u, 1);
    g_output(g, KB_DEC_PINS, 1);
}

static void column_select(const kb_gpio_t *g, int c)
{
    if (c < 8) {
        g_level(g, kb_col_direct[c], 0);
    } else {
        uint16_t zeros = (uint16_t)(KB_PB | (KB_DEC_PINS & ~dec_mask(kb_col_code[c]) & 0xFFu));  /* keep the port */
        if (zeros & 0xFFu) g_level(g, zeros, 0);
    }
}

static void precharge(const kb_gpio_t *g)
{
    g_level(g, KB_ROW_PE, 1);
    g_level(g, KB_ROW_PD, 1);
    g_dir(g, KB_ROW_PE, 1);
    g_dir(g, KB_ROW_PD, 1);
    g->delay_us(KB_PRECHARGE_US);
    g_dir(g, KB_ROW_PE, 0);
    g_dir(g, KB_ROW_PD, 0);
}

void kb_scan_init(const kb_gpio_t *g)
{
    columns_setup(g);
    g_input_pullup(g, KB_ROW_PE);
    g_input_pullup(g, KB_ROW_PD);
    g_input_pullup(g, KB_PIN_PC4);
    g_input_pullup(g, KB_PIN_ENC_A);
    g_input_pullup(g, KB_PIN_ENC_B);
}

int kb_scan_esc_held(const kb_gpio_t *g, int n)
{
    uint8_t s[16];
    if (n > 16) n = 16;
    columns_setup(g);
    g_input_pullup(g, KB_ROW_PE);
    g->delay_us(100);                                 /* pull-up settles */
    for (int i = 0; i < n; i++) {
        precharge(g);
        column_select(g, 0);
        g->delay_us(KB_SETTLE_US);
        s[i] = (g_in(g, KB_ROW_PE) & 0x01u) ? 0 : 1;  /* row 0 only (the PD rows have no pull-up yet) */
        columns_idle(g);
        g->delay_us(1000);
    }
    return kb_safe_mode_decide(s, n);
}

/* Port images of the matrix pins (bits of the allow-list only). Idle: direct columns and the decoder inputs
 * high (code 111 = no decoded column), the rows' output latch high (the precharge level; rows are inputs
 * except during the precharge), encoder / PC4 inputs. */
enum { PA_, PB_, PC_, PD_, PE_ };
static const uint8_t out_idle[5] = {0x01, 0x3F, 0x00, 0x7C, 0xF1};
static const uint8_t oe_idle[5]  = {0x01, 0x3F, 0x00, 0x00, 0xF0};   /* columns and decoder inputs: outputs */
#define OE_PRE_PD 0x7Cu                         /* precharge: rows PD2-PD6 ... */
#define OE_PRE_PE 0xF1u                         /* ... and PE0 driven (high) */

typedef struct { uint8_t port, out; } col_sel_t;
static col_sel_t sel[KB_COLS];                  /* port image with column c low */
static int plan_ok;

static int image_ok(unsigned port, uint8_t v)
{
    if (port < 5 && (v & ~allow[port]) == 0) return 1;
    violations++;
    return 0;
}

/* Build and check the per-column images once. A failed check disables the fast scan (keys read as up). */
static int scan_plan(void)
{
    int ok = 1;
    for (int c = 0; c < KB_COLS; c++) {
        uint16_t pin = c < 8 ? kb_col_direct[c] : (uint16_t)(KB_PB | (KB_DEC_PINS & ~dec_mask(kb_col_code[c]) & 0xFFu));
        unsigned p = pin >> 8;
        sel[c].port = (uint8_t)p;
        sel[c].out = (uint8_t)(out_idle[p] & ~pin);
        if (!kb_pin_allowed(pin) || !image_ok(p, sel[c].out)) ok = 0;
    }
    for (unsigned p = 0; p < 5; p++) {
        if (!image_ok(p, out_idle[p]) || !image_ok(p, oe_idle[p])) ok = 0;
    }
    if (!image_ok(PD_, OE_PRE_PD) || !image_ok(PE_, OE_PRE_PE)) ok = 0;
    return ok;
}

void kb_scan_matrix(const kb_gpio_t *g, uint8_t cols[KB_COLS])
{
    if (!plan_ok) plan_ok = scan_plan() ? 1 : -1;
    if (plan_ok < 0) {
        for (int c = 0; c < KB_COLS; c++) cols[c] = 0;
        return;
    }
    g->snap();
    for (unsigned p = 0; p < 5; p++) {             /* known state, also after the Esc check or anything else */
        if (p == PC_) continue;                    /* nothing to drive on port C */
        g->put_out(p, out_idle[p]);
        g->put_oe(p, oe_idle[p]);
    }
    for (int c = 0; c < KB_COLS; c++) {
        uint8_t pe, pd;
        g->put_oe(PE_, OE_PRE_PE);                 /* precharge: rows driven high, all columns idle */
        g->put_oe(PD_, OE_PRE_PD);
        g->delay_us(KB_PRECHARGE_US);
        g->put_oe(PE_, oe_idle[PE_]);              /* rows back to inputs (pull-ups) */
        g->put_oe(PD_, oe_idle[PD_]);
        g->put_out(sel[c].port, sel[c].out);       /* then the column low */
        g->delay_us(KB_SETTLE_US);
        pe = g->in(KB_ROW_PE);
        pd = g->in(KB_ROW_PD);
        cols[c] = (uint8_t)(~((pe & 0x01u) | ((pd & 0x7Cu) >> 1)) & 0x3Fu);   /* row r -> bit r, active-low */
        if (c == 14 && !(g->in(KB_PIN_PC4) & 0x10u)) {
            cols[c] |= 0x40u;                     /* row 6 = PC4 (no keycode) */
        }
        g->put_out(sel[c].port, out_idle[sel[c].port]);
    }
}

uint8_t kb_scan_encoder(const kb_gpio_t *g)
{
    uint8_t a = g_in(g, KB_PIN_ENC_A), b = g_in(g, KB_PIN_ENC_B);
    return (uint8_t)((a ? 0 : 1) | (b ? 0 : 2));
}
