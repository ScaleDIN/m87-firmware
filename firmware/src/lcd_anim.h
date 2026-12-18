#ifndef LCD_ANIM_H
#define LCD_ANIM_H
/* lcd_anim - installing the screen animations from the settings page (portable C99, host-tested).
 *
 * Where: the stock animation areas of the external flash, in stock's own format (one raw 240x135 RGB565 frame,
 * 0xFD20 bytes, at the start of each 64 KB block; SCREEN_FORMAT.md):
 *   boot animation  blocks 0x09-0x3A (up to 50 frames, from 0x09)
 *   animations      blocks 0x3B-0x7F (69 frames: animation 1 from 0x3B, animation 2 right after it)
 * Nothing below 0x090000 (blocks 0-8: icons, pictures, sprites) can be written (two guards: the range checks here and
 * lcd_bus_*; RECOVERY.md exception 2026-11-27). The stock firmware plays whatever is there, with the frame counts from
 * its own config record (and always 50 boot frames), which we never write.
 *
 * Header: the frame counts and delays of what was installed sit in the 736 unused bytes after frame 0
 * (0x3BFD20..0x3BFFFF; blank in the factory flash), as 16-byte records, the last valid one counting:
 *   magic "M87A" (u32 LE 0x4137384D), ver u8 = 1, n1 u8, n2 u8, 0, delay1 u16 LE, delay2 u16 LE (ms),
 *   crc32 u32 LE (zlib) of the 12 bytes before it.  n1 = 0xFF: none of ours, use stock's counts (factory put back).
 * No valid record: stock's counts and delay (lcd_stock_config). A new record goes into the first blank place;
 * erasing block 0x3B (frame 0) clears them all.
 * Boot animation: the same 16-byte records after boot frame 0 (0x09FD20, blank in the factory flash), magic "M87B"
 * (u32 LE 0x4237384D), ver 1, nb u8 (frames 1-50; 0xFF = stock's 50), 0, 0, delay u16 LE (ms), 0 u16, crc32.
 *
 * Protocol (OTA HID interface, report id 5, keyboard mode; reply [5][cmd][n][0][status][...]):
 *   0x32 BEGIN [frames u8, optional] -> [status][69][n1][n2][d1 u16][d2 u16]   screen stops reading the flash;
 *                                       with frames, the screen shows "ANIMATION k/frames" and a bar meanwhile
 *   0x33 ERASE [block u8 0x09-0x7F]  -> [status][block]      starts a 64 KB erase and returns (busy ~0.2-2 s)
 *   0x34 WRITE [addr u24][n u8 1-56][data]  -> [status]      programs inside one 256-byte page (waits for the
 *                                                             previous operation first, up to ~10 ms)
 *   0x38 WRITE, no reply (same payload): for streaming a frame at the USB pace (about twice as fast); a refused
 *        write only counts as an error (STATUS / CRC show it), so check every frame with CRC afterwards
 *   0x35 STATUS                      -> [status][busy][held][errors u8: refused 0x38 writes since BEGIN]
 *   0x39 INFO (no BEGIN needed)      -> [status][n1][n2][d1 u16][d2 u16][nb][db u16]   what the screen plays now
 *        (nb 50 / db = d1 when no boot header); with the read-only dump (0x12) the page reads the frames back
 *   0x36 CRC [addr u24][len u24 <= 0x10000] -> [status][crc32 u32]   (zlib) of the flash, for checking
 *   0x37 END [n1][n2][d1 u16][d2 u16][flags: bit0 = write the header]  -> [status][n1][n2]
 *        n1 + n2 <= 69 (or n1 = 0xFF), delays 10-2000 ms; then the screen uses them and plays again
 *        flags bit1 = the boot animation's header instead: [nb][0][delay u16][0 0][flags], nb 1-50 (or 0xFF);
 *        the boot animation then plays once
 *   status: 0 ok, 1 bad range / length, 3 invalid, 4 flash error, 5 busy (try again), 6 no BEGIN, 7 no screen,
 *           8 no blank header place (erase block 0x3B first)
 * Without a command for 15 s the screen goes back to playing (the header as it is on the flash). */
#include <stdint.h>
#include "lcd_core.h"

#define LCD_ANIM_MAGIC    0x4137384Du
#define LCD_ANIM_HDR      (LCD_ANIM_BLOCK * LCD_BLOCK + LCD_FRAME_BYTES)   /* 0x3BFD20 */
#define LCD_BOOT_HDR      (LCD_BOOT_BLOCK * LCD_BLOCK + LCD_FRAME_BYTES)   /* 0x09FD20 */
#define LCD_BOOT_MAGIC    0x4237384Du
#define LCD_ANIM_HDR_LEN  (LCD_BLOCK - LCD_FRAME_BYTES)        /* 736 */
#define LCD_ANIM_REC      16u
#define LCD_ANIM_IDLE_MS  15000u
#define LCD_ANIM_CHUNK    56u
#define LCD_ANIM_WRITE_NR 0x38u
#define LCD_ANIM_INFO     0x39u

enum { LA_OK = 0, LA_RANGE = 1, LA_INVALID = 3, LA_FLASH = 4, LA_BUSY = 5, LA_NOT_BEGUN = 6, LA_NO_SCREEN = 7,
       LA_FULL = 8 };

/* stock: the counts / delays in use (main's copy, also used for Fn+End / Fn+Home); send: one 64-byte report */
void lcd_anim_init(lcd_stock_t *stock, void (*send)(const uint8_t rep[64]));
/* header area bytes -> counts / delays over *st; 1 if a record of ours applied */
int  lcd_anim_parse(const uint8_t *area, uint32_t len, lcd_stock_t *st);
int  lcd_anim_parse_boot(const uint8_t *area, uint32_t len, lcd_stock_t *st);
int  lcd_anim_load(lcd_stock_t *st);               /* reads both header areas from the flash and parses them */
int  lcd_anim_handle_report(const uint8_t *rep, uint32_t len, uint32_t now_ms);   /* 1 = handled (0x32-0x37) */
void lcd_anim_poll(uint32_t now_ms);               /* the idle timeout */
int  lcd_anim_installing(void);
/* while installing with a frame count: the frame being written (1-based, from the last erased block) and the count;
 * 0 when not installing or no count was given */
int  lcd_anim_progress(uint32_t *done, uint32_t *total);

#endif
