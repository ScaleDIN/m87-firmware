#ifndef KB_CFG_H
#define KB_CFG_H
/* kb_cfg - keyboard settings: stored in internal flash, edited over USB (portable C99, host-tested).
 *
 * Storage: two 4 KB sectors at 0xE0000 (A) and 0xE1000 (B), which the stock firmware never touches
 * (re/flash_writes.md). Each holds at most one record: 16-byte header + kb_settings_t (512 bytes).
 *   header: magic "M87S" (u32 0x5338374D), version u16 = 3, length u16 = 1088, seq u32, crc32 u32 (zlib, of
 *   the settings bytes). v0.4-v0.6 wrote version 1 / 512 bytes: still loaded, with the default screen layout
 *   added and lcd_page 1 / 2 (animations) moved to 4 / 5; saved as version 2 from the next save on (the other
 *   sector keeps the old record until then, so older firmware still finds it). A save goes to the sector NOT holding the newest record (erase, program,
 *   read back), so a power cut mid-save leaves the previous record. No valid record = built-in defaults.
 *   The HAL refuses every erase/program outside these two sectors (and hal_b91.c checks again).
 *
 * Protocol: the OTA HID interface (report id 5, 64-byte reports [5][cmd][len][0][payload]), commands
 * 0x20-0x25; works in keyboard mode and in Esc safe mode (to repair bad settings). Every command
 * gets one reply with the same cmd. Little-endian.
 *   0x20 INFO      ->  [proto u8][mode u8: 1 keyboard / 0 safe][size u16][keys u8][layers u8][knob_max u8]
 *                      [source u8: 0 defaults / 1 sector A / 2 sector B][seq u32][unsaved u8]
 *   0x21 READ      [off u16][n u8 <= 56][which u8: 0 live / 1 defaults]  ->  [status][off u16][n][data]
 *   0x22 WRITE     [off u16][n u8 <= 56][data]  (into a staging copy)  ->  [status][off u16]
 *   0x23 APPLY     [crc32 u32 of the staging copy][flags u8: bit0 save]  ->  [status][seq u32][bad u16]
 *                  checks CRC and every field (bad = kb_settings_check index), then the staging copy
 *                  becomes the live settings, and is saved when bit0 is set
 *   0x24 DEFAULTS  [flags u8: bit0 save]  ->  [status][seq u32]
 *   0x25 KEYS      ->  [fn u8][15 bytes: debounced keys, bit idx]   (to pick a key by pressing it)
 * status: 0 ok, 1 bad offset/length, 2 CRC mismatch, 3 invalid setting, 4 flash error. */
#include <stdint.h>
#include "kb_core.h"

#define KB_CFG_PROTO     20u               /* 2 = v0.5: bytes 482-485 are the LCD settings (same layout);
                                           * 3 = v0.6: byte 486 = kb_flags (bit0 = 6KRO only) */
                                           /* 4 = v0.7: 1024 bytes, 512-1023 = screen layouts (lcd_screen.h);
                                            *     lcd_page 0-3 status pages, 4 / 5 the animations
                                            * 5 = v0.8: bytes 487-511 = RGB lighting (kb_rgb_t)
                                            * 6 = v0.8: 509-511 = RGB colour balance (were reserved, 0)
                                            * 7 = v0.8: RGB effects 2-6, zone mode 4 (chase), presets 0x28 / 0x29
                                            * 8 = v0.8: 1088 bytes, 1024-1087 = second RGB block (kb_rgb2_t);
                                            *     presets 40 bytes
                                            * 9 = v0.8: effect 7 custom scene (rgb2 byte 1031), scenes 0x2A-0x2C
                                            * 10 = v0.8: presets 41 bytes (+ the scene, 0xFF = none)
                                            * 11 = v0.8: installing screen animations, 0x32-0x37 (lcd_anim.h)
                                            * 12 = v0.8: font pack at 0xB0000, 0x3A-0x3D (font_pack.h)
                                            * 13 = v0.10: kb_flags bit1 = Mac mode; screen widgets 11 LINK
                                            *     (USB / Bluetooth host and state) and 12 OS (WIN / MAC)
                                            * 14 = v0.11: screen widget 13 BATT (battery level); LINK shows
                                            *     "2.4G" with the switch there
                                            * 15 = v0.11: live status 0x2D (host LEDs, connection, battery,
                                            *     WPM) for the page's preview
                                            * 16 = v0.11: screen brightness (byte 514, 0 full .. 9), keys
                                            *     0x7F0C / 0x7F0D (default Fn+knob)
                                            * 17 = v0.12: screen widget 14 SIGNAL (radio strength); live
                                            *     status 0x2D gains the RSSI byte (13 bytes)
                                            * 18 = v0.12: scenes 224 bytes (26-byte layers: phase), new layer
                                            *     flags; built-in effects drawn as scenes
                                            * 19 = v0.12: start-up lighting (rgb2 1041-1043), command 0x2E
                                            *     plays it now; layer effect 10 wpm
                                            * 20 = v0.12: kb_flags bit2 = Win key lock (0x7F04, Fn+Left
                                            *     Win); 0x7F0A shows the battery level while held; live
                                            *     status byte "mac" bit1 = Win key locked (OS widget) */
#define KB_CFG_BASE      0xE0000u
#define KB_CFG_SECTOR    0x1000u
#define KB_CFG_MAGIC     0x5338374Du
#define KB_CFG_VERSION   3u
#define KB_CFG_V2_SIZE   1024u            /* version 2 records (v0.7 - v0.8 before the second RGB block) */
#define KB_CFG_V1_SIZE   512u             /* version 1 records (v0.4-v0.6) */
#define KB_CFG_HDR       16u
#define KB_CFG_SIZE      1088u
#define KB_CFG_CHUNK     56u
#define KB_CFG_RESET_MS  3000u            /* hold the reset key (Fn+Esc) this long */
#define KB_CFG_PAGE_SAVE_MS 10000u        /* LCD page changed from the keyboard: saved after this quiet time */

enum { KB_CFG_OK = 0, KB_CFG_ERR_RANGE = 1, KB_CFG_ERR_CRC = 2, KB_CFG_ERR_INVALID = 3, KB_CFG_ERR_FLASH = 4 };

typedef struct {
    void (*read)(uint32_t addr, uint8_t *buf, uint32_t len);
    int  (*erase_sector)(uint32_t addr);                          /* 0 = ok */
    int  (*program)(uint32_t addr, const uint8_t *buf, uint32_t len); /* within one 256 B page; 0 = ok */
    void (*send_report)(const uint8_t rep[64]);
} kb_cfg_hal_t;

/* Loads the newest valid record (or defaults). keyboard = 0 in safe mode (INFO reports it). */
void kb_cfg_init(const kb_cfg_hal_t *hal, int keyboard);
const kb_settings_t *kb_cfg_live(void);
int  kb_cfg_handle_report(const uint8_t *rep, uint32_t len);   /* 1 = handled (0x20-0x25) */
int  kb_cfg_reset(int save);                                   /* status */
void kb_cfg_poll(uint32_t now_ms);        /* keyboard mode: reset key held KB_CFG_RESET_MS -> defaults, saved */
/* LCD page stepped with Fn+End / Fn+Home: live now, saved KB_CFG_PAGE_SAVE_MS after the last change
 * (kb_cfg_poll), so stepping through the pages costs one flash write. */
void kb_cfg_set_lcd_page(uint8_t page, uint32_t now_ms);
/* RGB changed with the Fn shortcuts: live now, saved like the LCD page (one write after KB_CFG_PAGE_SAVE_MS quiet) */
void kb_cfg_set_rgb(const kb_rgb_t *r, const kb_rgb2_t *r2, uint32_t now_ms);   /* r2 may be 0 (unchanged) */
/* kb_flags changed from the keyboard (Fn+Tab: Mac mode): live now, saved like the LCD page */
void kb_cfg_set_kb_flags(uint8_t flags, uint32_t now_ms);
/* screen brightness changed from the keyboard (Fn+knob): live now, saved like the LCD page */
void kb_cfg_set_lcd_dim(uint8_t dim, uint32_t now_ms);
/* one key changed from the VIA app (via.c): live now, saved like the LCD page; refused (-1) for an unknown code */
int  kb_cfg_set_key(int layer, int idx, uint16_t code, uint32_t now_ms);
void kb_cfg_reset_keymap(uint32_t now_ms);   /* VIA "reset keymap": both layers back to the defaults, saved the same way */
int  kb_cfg_save_pending(void);          /* 1 = a quiet-time save (page / RGB / key) is still to be written */
int  kb_cfg_source(void);                 /* 0 defaults, 1 A, 2 B */
uint32_t kb_cfg_seq(void);
uint32_t kb_cfg_crc32(uint32_t crc, const uint8_t *p, uint32_t n);   /* zlib, start 0 */

#endif
