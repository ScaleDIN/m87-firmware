#ifndef FONT_PACK_H
#define FONT_PACK_H
/* font_pack - the screen fonts' glyph pixels, kept out of the firmware image (portable C99, host-tested in
 * firmware/host/test_fontpack.py).
 *
 * Where: internal flash 0xB0000-0xDFFFF (192 KB; stock never erases, writes or reads 0x8C000-0xF9FFF,
 * re/flash_writes.md; RECOVERY.md exception 2026-11-27). Only this module writes there, through its own HAL whose
 * guard (hal_b91.c font_allowed) refuses anything outside the range.
 * Format (firmware/src/lcd_font_pack.bin, made by firmware/host/gen_font.py with lcd_font.c):
 *   'M87F' (u32 LE 0x4637384D), version u16 = 1, 0 u16, data length u32, data CRC-32 u32 (zlib), then the data.
 * A pack counts only if its length and CRC are the ones this build was generated with (lcd_font_pack_len / _crc), and
 * the data read through the memory map (the xip pointer: flash 0xB0000 as the CPU sees it, which depends on the
 * bank we run from) equals what a direct flash read gives and has that CRC. Otherwise lcd_font_data() is 0 and the
 * status pages are drawn without text.
 *
 * Protocol (OTA HID interface, report id 5, keyboard mode; reply [5][cmd][n][0][status][...]):
 *   0x3A INFO                         -> [status][ok u8][need len u32][need crc u32][found len u32][found crc u32]
 *                                        [candidate used u8, 0xFF none]
 *   0x3B ERASE [sector u8 0-47]       -> [status][sector]   4 KB at 0xB0000 + 4 KB x sector (the text goes off first)
 *   0x3C WRITE [off u24][n u8 1-56][data]  -> [status]    at 0xB0000 + off, inside one 256-byte page
 *   0x3D DONE                         -> [status][ok u8]   checks the pack again; the screen redraws with it
 *   status: 0 ok, 1 bad range / length, 4 flash error */
#include <stdint.h>
#include "kb_cfg.h"

#define FONT_PACK_BASE   0xB0000u
#define FONT_PACK_SIZE   0x30000u
#define FONT_PACK_MAGIC  0x4637384Du
#define FONT_PACK_HDR    16u

/* hal: read / erase / program / send (kb_cfg_hal_t, guarded to the range); xip[n]: where 0xB0000 may show in
 * memory (the mapping depends on the bank we run from: each candidate is tried, the first whose bytes equal a direct
 * read and pass the CRC is used; INFO reports which, 0xFF none). Returns 1 when a matching pack was found. */
#define FONT_PACK_XIP_MAX 4
int  font_pack_init(const kb_cfg_hal_t *hal, const uint8_t *const *xip, int n);
int  font_pack_ok(void);
int  font_pack_handle_report(const uint8_t *rep, uint32_t len);   /* 1 = handled (0x3A-0x3D) */
void font_pack_on_change(void (*cb)(void));      /* called when the fonts appear or go (the screen redraws) */

#endif
