/* lcd_core.c - shared SPI bus (LCD + external flash; writes only from 0x3B0000) and the screen state machine. */
#include <string.h>
#include "lcd_core.h"
#include "lcd_status.h"

/* ================================================================ bus */
static const lcd_port_t *P;

void lcd_bus_init(const lcd_port_t *port)
{
    P = port;
}

int lcd_bus_ready(void)
{
    return P != 0;
}

int lcd_bus_busy(void)
{
    return P && P->busy && P->busy();
}

/* Every synchronous operation first lets a running DMA transfer finish: nothing may switch the
 * chip-select or start another transfer under it. */
static void idle(void)
{
    while (lcd_bus_busy()) {
    }
}

static int read_ok(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    return P && buf && len && addr < LCD_FLASH_SIZE && len <= LCD_FLASH_SIZE - addr;
}

int lcd_bus_flash_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint8_t c[4] = {0x03, (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr};
    if (!read_ok(addr, buf, len)) {
        return -1;
    }
    idle();
    P->select(LCD_DEV_FLASH);
    P->xfer(c, 4, buf, len);
    return 0;
}

int lcd_bus_flash_read_start(uint32_t addr, uint8_t *buf, uint32_t len)
{
    static uint8_t c[4] __attribute__((aligned(4)));   /* DMA reads it after we return */
    if (!read_ok(addr, buf, len)) {
        return -1;
    }
    idle();
    c[0] = 0x03; c[1] = (uint8_t)(addr >> 16); c[2] = (uint8_t)(addr >> 8); c[3] = (uint8_t)addr;
    P->select(LCD_DEV_FLASH);
    if (P->xfer_start) P->xfer_start(c, 4, buf, len);
    else P->xfer(c, 4, buf, len);
    return 0;
}

/* ---- writing: boot animation and animations only (LCD_WRITE_BASE up), see lcd_core.h */
static int write_ok(uint32_t addr, uint32_t n)
{
    return P && n && addr >= LCD_WRITE_BASE && addr < LCD_FLASH_SIZE && n <= LCD_FLASH_SIZE - addr;
}

int lcd_bus_flash_status(void)
{
    static const uint8_t c[1] = {0x05};
    uint8_t sr = 0xFF;
    if (!P) {
        return -1;
    }
    idle();
    P->select(LCD_DEV_FLASH);
    P->xfer(c, 1, &sr, 1);
    return sr;
}

static void write_enable(void)
{
    static const uint8_t c[1] = {0x06};
    P->xfer(c, 1, 0, 0);
}

int lcd_bus_flash_erase_block(uint32_t addr)
{
    uint8_t c[4] = {0xD8, (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr};
    if (!write_ok(addr, LCD_BLOCK) || (addr & (LCD_BLOCK - 1u))) {
        return -1;
    }
    idle();
    P->select(LCD_DEV_FLASH);
    write_enable();
    P->xfer(c, 4, 0, 0);
    return 0;
}

int lcd_bus_flash_program(uint32_t addr, const uint8_t *buf, uint32_t n)
{
    static uint8_t c[4 + LCD_FLASH_PAGE];
    if (!buf || !write_ok(addr, n) || n > LCD_FLASH_PAGE || (addr & (LCD_FLASH_PAGE - 1u)) + n > LCD_FLASH_PAGE) {
        return -1;
    }
    idle();
    c[0] = 0x02; c[1] = (uint8_t)(addr >> 16); c[2] = (uint8_t)(addr >> 8); c[3] = (uint8_t)addr;
    memcpy(c + 4, buf, n);
    P->select(LCD_DEV_FLASH);
    write_enable();
    P->xfer(c, 4 + n, 0, 0);
    return 0;
}

void lcd_bus_flash_ids(uint8_t jedec[3], uint8_t rems[2])
{
    static const uint8_t c9f[1] = {0x9F};
    static const uint8_t c90[4] = {0x90, 0, 0, 0};
    memset(jedec, 0, 3);
    memset(rems, 0, 2);
    if (!P) {
        return;
    }
    idle();
    P->select(LCD_DEV_FLASH);
    P->xfer(c9f, 1, jedec, 3);
    P->xfer(c90, 4, rems, 2);
}

static void lcd_write(uint8_t cmd, const uint8_t *data, uint32_t n, int async)
{
    if (!P) {
        return;
    }
    idle();
    P->select(LCD_DEV_LCD);
    P->dc(0);
    P->xfer(&cmd, 1, 0, 0);
    if (n) {
        P->dc(1);
        if (async && P->xfer_start) P->xfer_start(data, n, 0, 0);
        else P->xfer(data, n, 0, 0);
    }
}

void lcd_bus_lcd_write(uint8_t cmd, const uint8_t *data, uint32_t n)
{
    lcd_write(cmd, data, n, 0);
}

void lcd_bus_lcd_write_start(uint8_t cmd, const uint8_t *data, uint32_t n)
{
    lcd_write(cmd, data, n, 1);
}

/* ================================================================ stock config record */
void lcd_stock_config(const uint8_t *sector, uint32_t len, lcd_stock_t *out)
{
    const uint8_t *r = 0;
    out->n1 = 45;
    out->n2 = 24;
    out->delay_ms = 100;
    out->delay2_ms = 0;
    out->boot_n = 0;
    out->boot_delay_ms = 0;
    for (uint32_t off = 0; sector && off + 64 <= len; off += 64) {
        if (sector[off] != 0xFF) {
            r = sector + off;                /* records are appended: the last used slot is the newest */
        }
    }
    if (r) {
        uint32_t n1 = r[0x22], n2 = r[0x2E], d = (uint32_t)r[0x2B] | (uint32_t)r[0x2C] << 8;
        if (n1 + n2 <= LCD_ANIM_MAX && d >= 1 && d <= 10000) {
            out->n1 = (uint8_t)n1;
            out->n2 = (uint8_t)n2;
            out->delay_ms = (uint16_t)d;
        }
    }
}

/* ================================================================ screen */
/* ST7789 init, as stock (HANDOFF_v0.5.md): cmd, n params, params...; 0x11 is followed by a 120 ms wait */
static const uint8_t init_seq[] = {
    0x11, 0,
    0x36, 1, 0x70,
    0x3A, 1, 0x05,
    0x21, 0,
    0xB2, 5, 0x05, 0x05, 0x00, 0x33, 0x33,
    0xB7, 1, 0x23,
    0xBB, 1, 0x22,
    0xC0, 1, 0x2C,
    0xC2, 1, 0x01,
    0xC3, 1, 0x13,
    0xC4, 1, 0x20,
    0xC6, 1, 0x0F,
    0xD0, 2, 0xA4, 0xA1,
    0xD6, 1, 0xA1,
    0xE0, 14, 0x70, 0x06, 0x0C, 0x08, 0x09, 0x27, 0x2E, 0x34, 0x46, 0x37, 0x13, 0x13, 0x25, 0x2A,
    0xE1, 14, 0x70, 0x04, 0x08, 0x09, 0x07, 0x03, 0x2C, 0x42, 0x42, 0x38, 0x14, 0x14, 0x27, 0x2C,
    0x29, 0,
};

enum { S_OFF, S_RESET, S_INIT, S_RUN };
enum { J_NONE, J_RBEGIN, J_RENDER, J_READ, J_RWAIT, J_WIN, J_WRITE, J_WWAIT };

typedef struct {
    uint32_t addr;
    uint8_t  render;                         /* 1 = draw the status page, 0 = raw full-screen frame from flash */
} job_t;

static int state, step;
static uint32_t wait_until;
static int waiting;
static lcd_stock_t stock;

static job_t q[2];
static int qn, qi;                           /* queued jobs, index of the current one */
static int jst;
static uint32_t jaddr, jtotal;
static int render_y;                         /* next row of the status page being drawn */
/* what the status page shows: drawn again when any of it changes */
static lcd_status_t st_shown, st_next;
static lcd_screen_t scr_shown, scr_next;
static int st_valid;
/* one whole picture, as stock: read from the flash in one DMA transfer, then sent to the LCD in one */
static uint8_t fb[LCD_FRAME_BYTES] __attribute__((aligned(4)));

static int hold, hold_ok;                    /* installing: no flash reads / that has taken hold */
static int cur_page;                         /* page being shown (0-3 status, 4 / 5 animations), -1 none */
static uint32_t frame_n, frame_t;            /* next animation frame, when the last one started */
static int frame_started;
static int booting, boot_page_seen;
static uint8_t boot_page;
static uint32_t boot_n;
static int first_done, bl_on;
static uint32_t first_t;
static lcd_stats_t stats;

static void wait_ms(uint32_t now, uint32_t ms)
{
    wait_until = now + ms;
    waiting = 1;
}

static int due(uint32_t now, uint32_t t)
{
    return (int32_t)(now - t) >= 0;
}

static void put_be16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void queue_clear(void)
{
    qn = qi = 0;
    jst = J_NONE;
}

static void queue_add(uint32_t addr, int render)
{
    if (qn < (int)(sizeof q / sizeof q[0])) {
        q[qn].addr = addr;
        q[qn].render = (uint8_t)render;
        qn++;
    }
}

static void job_begin(void)
{
    const job_t *j = &q[qi];
    jtotal = LCD_FRAME_BYTES;
    if (j->render) {
        st_shown = st_next;                  /* this picture shows exactly this */
        scr_shown = scr_next;
        st_valid = 1;
        jst = J_RBEGIN;                      /* layout in its own lcd_task call, then the rows */
    } else {
        jaddr = j->addr;
        jst = (j->addr / LCD_BLOCK) < (LCD_FLASH_SIZE / LCD_BLOCK) ? J_READ : J_NONE;
    }
}

/* one step of the current job; returns 1 when the job has finished (drawn or skipped) */
static int job_step(void)
{
    uint8_t p[4];
    switch (jst) {
    case J_RBEGIN:
        lcd_status_begin(&st_shown, &scr_shown, cur_page);
        render_y = 0;
        jst = J_RENDER;
        return 0;
    case J_RENDER:                           /* a few rows per call, so the key scan never waits long */
        lcd_status_rows(fb, render_y, render_y + LCD_RENDER_ROWS);
        render_y += LCD_RENDER_ROWS;
        if (render_y >= LCD_H) {
            stats.renders++;
            jst = J_WIN;
        }
        return 0;
    case J_READ:
        if (lcd_bus_flash_read_start(jaddr, fb, jtotal) != 0) {
            return 1;
        }
        jst = J_RWAIT;
        return 0;
    case J_RWAIT:                            /* run() only gets here once the transfer has finished */
        jst = J_WIN;
        return 0;
    case J_WIN:
        put_be16(p, LCD_X_OFF);
        put_be16(p + 2, LCD_W - 1u + LCD_X_OFF);
        lcd_bus_lcd_write(0x2A, p, 4);
        put_be16(p, LCD_Y_OFF);
        put_be16(p + 2, LCD_H - 1u + LCD_Y_OFF);
        lcd_bus_lcd_write(0x2B, p, 4);
        jst = J_WRITE;
        return 0;
    case J_WRITE:
        lcd_bus_lcd_write_start(0x2C, fb, jtotal);
        jst = J_WWAIT;
        return 0;
    case J_WWAIT:
        return 1;
    default:
        return 1;
    }
}

static int page_ok(int p, const lcd_stock_t *s, int npages)
{
    if (p < LCD_STATUS_PAGES) return p < npages;
    return (p == LCD_PAGE_ANIM1 && s->n1) || (p == LCD_PAGE_ANIM2 && s->n2);
}

static int effective_page(uint8_t page, int npages)
{
    return page < LCD_PAGES && page_ok(page, &stock, npages) ? page : 0;
}

uint8_t lcd_page_step(uint8_t page, int dir, const lcd_stock_t *s, int npages)
{
    int p = page < LCD_PAGES ? page : 0;
    for (int i = 0; i < (int)LCD_PAGES; i++) {
        p = (p + (dir < 0 ? (int)LCD_PAGES - 1 : 1)) % (int)LCD_PAGES;
        if (page_ok(p, s, npages)) {
            break;
        }
    }
    return (uint8_t)p;
}

static void start_page(int page)
{
    queue_clear();
    cur_page = page;
    stats.shown_page = (uint8_t)page;
    st_valid = 0;                            /* a status page is drawn on the next call */
    frame_n = 0;
    frame_started = 0;                       /* first animation frame right away */
}

int lcd_init(const lcd_stock_t *st, int boot_anim, uint32_t now_ms)
{
    uint8_t jedec[3], rems[2];
    memset(&stats, 0, sizeof stats);
    stats.shown_page = 0xFF;
    state = S_OFF;
    queue_clear();
    cur_page = -1;
    hold = hold_ok = 0;
    first_done = bl_on = 0;
    waiting = 0;
    if (!lcd_bus_ready()) {
        return -1;
    }
    lcd_bus_flash_ids(jedec, rems);
    if (((uint32_t)rems[0] << 8 | rems[1]) != LCD_FLASH_REMS) {
        return -1;                           /* not the stock image flash: leave the screen alone */
    }
    stock = *st;
    if ((uint32_t)stock.n1 + stock.n2 > LCD_ANIM_MAX) {
        stock.n1 = 45;
        stock.n2 = 24;
    }
    if (!stock.delay_ms) stock.delay_ms = 100;
    booting = boot_anim ? 1 : 0;
    stats.booting = (uint8_t)booting;
    boot_n = 0;
    boot_page_seen = 0;
    frame_started = 0;
    P->backlight(0);
    state = S_RESET;
    step = 0;
    (void)now_ms;
    return 0;
}

int lcd_active(void)
{
    return state != S_OFF;
}

void lcd_hold(int on)
{
    hold = on ? 1 : 0;
    hold_ok = 0;
}

void lcd_redraw(void)
{
    st_valid = 0;
}

void lcd_play_boot(void)
{
    if (state == S_OFF) return;
    booting = 1;
    boot_n = 0;
    boot_page_seen = 0;
    frame_started = 0;
    cur_page = -1;                           /* afterwards the page is drawn again over the last boot frame */
}

int lcd_flash_held(void)
{
    /* the hold has taken effect: nothing will read the flash any more; a transfer still running can only be a
     * picture going to the LCD (every bus operation waits for it) */
    return hold && (hold_ok || state != S_RUN);
}

int lcd_flash_quiet(void)
{
    /* before S_RUN (reset / init sequence) nothing reads the flash either */
    return hold && (hold_ok || state != S_RUN) && !lcd_bus_busy();
}

void lcd_set_stock(const lcd_stock_t *st)
{
    stock = *st;
    if ((uint32_t)stock.n1 + stock.n2 > LCD_ANIM_MAX) {
        stock.n1 = 45;
        stock.n2 = 24;
    }
    if (!stock.delay_ms) stock.delay_ms = 100;
    if (state == S_RUN && cur_page >= LCD_STATUS_PAGES && !lcd_bus_busy()) start_page(cur_page);   /* from frame 0 */
}

void lcd_get_stats(lcd_stats_t *st)
{
    stats.backlight = (uint8_t)bl_on;
    stats.booting = (uint8_t)booting;
    *st = stats;
}

static uint32_t frame_delay(const lcd_inputs_t *in)
{
    uint32_t d = in->delay_ms;
    if (d == 0) return cur_page == LCD_PAGE_ANIM2 && stock.delay2_ms ? stock.delay2_ms : stock.delay_ms;
    if (d < LCD_DELAY_MIN) return LCD_DELAY_MIN;
    return d > LCD_DELAY_MAX ? LCD_DELAY_MAX : d;
}

/* start the next animation / boot frame once its time has come; 1 if one was queued */
static int next_frame(uint32_t now, uint32_t delay, uint32_t block)
{
    if (frame_started && !due(now, frame_t + delay)) {
        return 0;
    }
    frame_started = 1;
    frame_t = now;
    queue_clear();
    queue_add(block * LCD_BLOCK, 0);
    return 1;
}

static void run(uint32_t now, const lcd_inputs_t *in)
{
    int npages = in->screen ? in->screen->npages : 1;
    int want = effective_page(in->page, npages);
    uint32_t delay;

    if (lcd_bus_busy()) {
        return;                              /* a DMA transfer is running: come back later, never wait */
    }
    if (hold) {                              /* installing: nothing that reads the flash */
        if (want >= LCD_STATUS_PAGES) want = 0;
        if (booting) {
            booting = 0;
            queue_clear();
        }
        if (cur_page >= LCD_STATUS_PAGES || cur_page < 0) start_page(want);
        hold_ok = 1;
    }
    delay = frame_delay(in);
    if (booting) {
        if (!boot_page_seen) {
            boot_page_seen = 1;
            boot_page = in->page;
        } else if (in->page != boot_page) {
            booting = 0;                     /* a page key during the boot animation skips it */
            queue_clear();
        }
    }
    if (!booting && want != cur_page) {
        start_page(want);                    /* also aborts whatever was being drawn */
    }

    if (first_done && !bl_on && due(now, first_t + LCD_BACKLIGHT_MS)) {
        bl_on = 1;
        P->backlight(1);
    }

    if (qi < qn) {
        if (jst == J_NONE) {
            job_begin();
            if (jst == J_NONE) {             /* refused before any bus traffic */
                qi++;
                return;
            }
        }
        if (job_step()) {
            jst = J_NONE;
            if (++qi >= qn) {                /* picture complete */
                queue_clear();
                stats.frames++;
                if (!first_done) {
                    first_done = 1;
                    first_t = now;
                }
            }
        }
        return;
    }

    /* nothing being drawn: what's next? */
    if (booting) {
        uint32_t bn = stock.boot_n && stock.boot_n <= LCD_BOOT_FRAMES ? stock.boot_n : LCD_BOOT_FRAMES;
        uint32_t bd = stock.boot_delay_ms ? stock.boot_delay_ms : delay;
        if (boot_n >= bn) {
            if (!frame_started || due(now, frame_t + bd)) {
                booting = 0;                 /* last frame has had its time: on to the page */
            }
            return;
        }
        if (next_frame(now, bd, LCD_BOOT_BLOCK + boot_n)) {
            boot_n++;
        }
        return;
    }
    if (cur_page < LCD_STATUS_PAGES) {
        if (in->status && in->screen &&
            (!st_valid || !lcd_status_same(in->status, &st_shown) || memcmp(in->screen, &scr_shown, sizeof scr_shown))) {
            st_next = *in->status;
            scr_next = *in->screen;
            queue_add(0, 1);
        }
        return;
    }
    {
        uint32_t n = cur_page == LCD_PAGE_ANIM1 ? stock.n1 : stock.n2;
        uint32_t base = LCD_ANIM_BLOCK + (cur_page == LCD_PAGE_ANIM1 ? 0u : stock.n1);
        if (frame_n >= n) {
            frame_n = 0;
        }
        if (next_frame(now, delay, base + frame_n)) {
            frame_n++;
        }
    }
}

void lcd_task(uint32_t now_ms, const lcd_inputs_t *in)
{
    if (state == S_OFF) {
        return;
    }
    if (waiting) {
        if (!due(now_ms, wait_until)) {
            return;
        }
        waiting = 0;
    }
    switch (state) {
    case S_RESET:                            /* pin low 20 ms, high 20 ms, low 120 ms (inverter on the board) */
        P->reset_pin(step == 1);
        wait_ms(now_ms, step == 2 ? 120 : 20);
        if (++step == 3) {
            state = S_INIT;
            step = 0;
        }
        break;
    case S_INIT: {
        uint8_t cmd = init_seq[step], n = init_seq[step + 1];
        lcd_bus_lcd_write(cmd, &init_seq[step + 2], n);
        step += 2 + n;
        if (cmd == 0x11) {
            wait_ms(now_ms, 120);            /* sleep out */
        }
        if (step >= (int)sizeof init_seq) {
            state = S_RUN;
        }
        break;
    }
    case S_RUN:
        run(now_ms, in);
        break;
    default:
        break;
    }
}
