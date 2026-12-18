#ifndef LCD_CORE_H
#define LCD_CORE_H
/* lcd_core - the M87's 240x135 ST7789 screen, fed from the external SPI NOR flash (portable C99, host-tested).
 *
 * Two layers, both portable (no chip code; firmware/host/lcd_sim.c runs them against a fake bus):
 *
 *  1. Bus (lcd_bus_*): the LCD and the external flash share one SPI bus. This is the ONLY code that talks to
 *     either chip. SAFETY #1: the flash must never see LCD traffic (pixel bytes could spell 06 + C7 =
 *     chip erase), so every operation selects its own device first. Flash commands here: 03 (read), 9F / 90
 *     (IDs), 05 (status) and, since v0.8 (animations, RECOVERY.md exception 2026-11-27), 06 + D8 (64 KB block
 *     erase) and 06 + 02 (page program), both refused below LCD_WRITE_BASE = 0x090000 (the boot animation's first
 *     block): the icons, pictures and sprites in blocks 0-8 can't be erased or written. No chip erase (C7 / 60)
 *     and no status-register write exist.
 *
 *  2. Screen (lcd_*): a non-blocking state machine. A picture is read from the flash into a RAM buffer with
 *     one DMA transfer, then sent to the LCD with another (as stock does); lcd_task() starts at most one of them
 *     per call and returns while it runs (it never waits: delays are deadlines), so the 1 ms key scan and USB keep
 *     running alongside. Pictures come straight from the stock flash contents (SCREEN_FORMAT.md):
 *       pages 0-3  the status pages (v0.7): drawn into the RAM buffer by lcd_status.c a few rows per call (no
 *                  flash reads), then sent like a picture; drawn again whenever what they show changes
 *       page 4     animation 1: raw frames at blocks 0x3B + n (n < n1)
 *       page 5     animation 2: raw frames at blocks 0x3B + n1 + n (n < n2)
 *       boot    50 raw frames in blocks 0x09..0x3A, once, before the selected page
 *     Frame counts and the default frame delay come from the stock config record (lcd_stock_config), read-only.
 *     No LCD at all if the flash's REMS ID is not 5E 16 (the stock firmware checks the same). */
#include <stdint.h>
#include "lcd_screen.h"
#include "lcd_status.h"

#define LCD_W            240
#define LCD_H            135
#define LCD_X_OFF        40              /* panel RAM column of screen x 0 */
#define LCD_Y_OFF        53              /* panel RAM row of screen y 0 */
#define LCD_FRAME_BYTES  (LCD_W * LCD_H * 2)   /* 0xFD20, RGB565 big-endian */
#define LCD_BLOCK        0x10000u
#define LCD_FLASH_SIZE   0x800000u       /* 8 MB Zbit 25VQ64 */
#define LCD_FLASH_REMS   0x5E16u         /* manufacturer 5E, device 16 */
#define LCD_BOOT_BLOCK   0x09u
#define LCD_BOOT_FRAMES  50u
#define LCD_ANIM_BLOCK   0x3Bu
#define LCD_ANIM_MAX     69u             /* blocks 0x3B..0x7F */
#define LCD_WRITE_BASE   (LCD_BOOT_BLOCK * LCD_BLOCK)   /* 0x090000: boot animation and animations may be written */
#define LCD_FLASH_PAGE   256u
#define LCD_STATUS_PAGES 4
#define LCD_PAGE_ANIM1   4u
#define LCD_PAGE_ANIM2   5u
#define LCD_PAGES        6u
#define LCD_RENDER_ROWS  1               /* status-page rows drawn per lcd_task call (4 rows took 3.4 ms) */
#define LCD_DELAY_MIN    10u             /* ms; settings may ask for 0 (= stock) or 10..2000 */
#define LCD_DELAY_MAX    2000u
#define LCD_BACKLIGHT_MS 100u            /* backlight on this long after the first full picture (as stock) */

enum { LCD_DEV_FLASH = 0, LCD_DEV_LCD = 1 };

/* Raw bus, provided by the platform (lcd_b91.c on the keyboard, lcd_sim.c on the host). */
typedef struct {
    void (*select)(int dev);         /* route the chip-select to dev; the other device's CS stays high */
    void (*dc)(int level);           /* LCD D/C: 0 command, 1 data */
    /* one chip-select-low burst on the selected device: wn bytes out, then rn bytes in (rd may be 0) */
    void (*xfer)(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn);
    /* the same, started by DMA and returning at once (0 = not supported: xfer is used). Buffers are
     * word-aligned and stay untouched until busy() returns 0. */
    void (*xfer_start)(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn);
    int  (*busy)(void);              /* a started transfer is still running */
    void (*reset_pin)(int level);    /* LCD reset line as the MCU drives it (inverted on the board) */
    void (*backlight)(int on);
} lcd_port_t;

/* ---------------------------------------------------------------- bus (also used by dump.c via hal_b91) */
void lcd_bus_init(const lcd_port_t *port);
int  lcd_bus_ready(void);
/* 03 read; refused (-1) outside the chip or with len 0 */
int  lcd_bus_flash_read(uint32_t addr, uint8_t *buf, uint32_t len);
void lcd_bus_flash_ids(uint8_t jedec[3], uint8_t rems[2]);
/* one LCD command with its parameter / pixel bytes (D/C low for cmd, high for data) */
void lcd_bus_lcd_write(uint8_t cmd, const uint8_t *data, uint32_t n);
/* DMA versions: start and return; lcd_bus_busy() says when done. Every other bus call waits for it first. */
int  lcd_bus_busy(void);
int  lcd_bus_flash_read_start(uint32_t addr, uint8_t *buf, uint32_t len);
void lcd_bus_lcd_write_start(uint8_t cmd, const uint8_t *data, uint32_t n);
/* writing (animations only): status register 1 (bit 0 = busy), -1 without a bus; erase one 64 KB block / program
 * 1-256 bytes inside one 256-byte page. Both start the operation and return (the chip is busy afterwards); -1 =
 * refused (below LCD_WRITE_BASE, past the chip, unaligned, crossing a page). Nothing else may read the flash
 * while it is busy: the caller holds the screen (lcd_hold). */
int  lcd_bus_flash_status(void);
int  lcd_bus_flash_erase_block(uint32_t addr);
int  lcd_bus_flash_program(uint32_t addr, const uint8_t *buf, uint32_t n);

/* ---------------------------------------------------------------- stock config (read-only) */
typedef struct {
    uint8_t  n1, n2;                 /* animation 1 / 2 frame counts, n1 + n2 <= 69 */
    uint16_t delay_ms;               /* frame delay (animation 1; both in stock) */
    uint16_t delay2_ms;              /* animation 2's own delay (installed animations), 0 = delay_ms */
    uint8_t  boot_n;                 /* boot animation frames (an installed one), 0 = stock's 50 */
    uint16_t boot_delay_ms;          /* its frame time, 0 = the animations' */
} lcd_stock_t;

/* Newest 64-byte record of stock's wear-levelled config sector (internal 0x83000) -> counts and delay;
 * anything implausible -> stock defaults 45 / 24 / 100 ms. sector = the 4 KB sector's bytes. */
void lcd_stock_config(const uint8_t *sector, uint32_t len, lcd_stock_t *out);

/* ---------------------------------------------------------------- screen */
typedef struct {
    uint8_t  page;                   /* 0-3 status page, 4 / 5 animation (missing page / empty animation: page 0) */
    uint16_t delay_ms;               /* animation frame delay, 0 = stock's */
    const lcd_status_t *status;      /* live data for the status pages */
    const lcd_screen_t *screen;      /* the layouts and colours */
} lcd_inputs_t;

/* Checks the flash ID, then starts the reset + init sequence. boot_anim: play the boot animation first.
 * Returns 0 when the screen is in use, -1 when it stays off (unknown flash). */
int  lcd_init(const lcd_stock_t *stock, int boot_anim, uint32_t now_ms);
void lcd_task(uint32_t now_ms, const lcd_inputs_t *in);
int  lcd_active(void);
/* installing animations: on = no flash reads (an animation page shows status page 1 meanwhile, the boot animation
 * stops); lcd_flash_quiet() says when that has taken hold and no transfer runs. lcd_set_stock: new frame counts /
 * delays (after an install), the animation shown starts again. */
void lcd_hold(int on);
int  lcd_flash_quiet(void);
int  lcd_flash_held(void);                         /* the same, a running LCD transfer allowed (waited for) */
void lcd_set_stock(const lcd_stock_t *stock);
void lcd_play_boot(void);            /* play the boot animation once now (after installing one) */
void lcd_redraw(void);               /* draw the status page again (the fonts came or went) */
/* page after `page` stepping dir (+1 / -1): status pages 0..npages-1, then the animations that have frames */
uint8_t lcd_page_step(uint8_t page, int dir, const lcd_stock_t *stock, int npages);

/* diagnostics (tests) */
typedef struct {
    uint32_t frames;                 /* pictures completed (status page = 1, animation frame = 1) */
    uint32_t renders;                /* status pages drawn */
    uint8_t  shown_page;             /* page currently on screen, 0xFF while booting / not yet */
    uint8_t  backlight;
    uint8_t  booting;
} lcd_stats_t;
void lcd_get_stats(lcd_stats_t *st);

#endif
