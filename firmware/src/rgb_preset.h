#ifndef RGB_PRESET_H
#define RGB_PRESET_H
/* rgb_preset - RGB lighting presets kept on the keyboard (portable C99, host-tested).
 *
 * Storage: two 4 KB sectors at 0xE2000 (A) and 0xE3000 (B), right after the settings (0xE0000-0xE1FFF); stock never
 * touches 0x8C000-0xF9FFF (re/flash_writes.md; RECOVERY.md exception extended 2026-11-27). Same scheme as kb_cfg:
 * one record per sector, a save goes to the sector NOT holding the newest record (erase, program, read back), so a
 * power cut mid-save keeps the previous presets. No valid record = no presets.
 *   header: magic "M87P" (u32 0x5038374D), version u16 = 5, length u16 = 1224, seq u32, crc32 u32 (zlib, of the body)
 *   body: 8 preset slots x 41 bytes: [used u8: 0 / 1][name: 15 bytes, zero-padded][look: 18 bytes][look2: 6 bytes]
 *         [scene u8], then 4 custom scenes x 224 bytes (rgb_scene_t, rgb_core.h; version 4: 216, no phase byte)
 *   look = kb_rgb_t bytes 1-6, 8-16, 22-24 (on/off, effect, hue, sat, brightness, speed, zones, colour balance),
 *   look2 = kb_rgb2_t bytes 1-6 (colour range, background colour and brightness, ripple distance, fade); the current
 *   cap and the LED places stay the keyboard's own. scene = kb_rgb2_t byte 7, the custom scene effect 7 plays (0-3);
 *   0xFF = none stored (the scene selected at the time stays). Older records still load, every preset with scene 0xFF:
 *   version 3 (40-byte slots), 2 (the same, no scenes), 1 (34-byte slots, no look2: look2 from rgb2_defaults() of
 *   the preset's own look); version 1 / 2 records have no scenes (empty).
 *
 * Protocol (OTA HID interface, report id 5, keyboard mode):
 *   0x28 PRESET_READ   [slot u8]             ->  [status][slot][41 bytes]
 *   0x29 PRESET_WRITE  [slot u8][41 bytes]   ->  [status][slot]     (saved at once; used = 0 deletes the slot)
 *        a 40-byte write (protocol 8 / 9 pages) is taken as scene 0xFF
 *   0x2A SCENE_READ    [scene][off u8][n u8 <= 56]            ->  [status][scene][off][n][data]
 *   0x2B SCENE_WRITE   [scene][off u8][n u8 <= 56][data]      ->  [status][scene][off]   (into a staging copy)
 *   0x2C SCENE_APPLY   [scene][crc32 u32 of the 224 staged bytes (216 before protocol 18)][flags: bit0 save]
 *                                                             ->  [status][scene][bad u8: byte offset, 0xFF none]
 *        the staged scene is checked (rgb_scene_check), becomes the live one at once, and is saved when bit0 is set
 *   status: 0 ok, 1 bad slot / length, 2 CRC mismatch, 3 invalid, 4 flash error (kb_cfg.h codes)
 * Fn+PgUp / Fn+PgDn (stock's side-LED keys 0x7F05 / 0x7F06) load the next / previous used preset. */
#include <stdint.h>
#include "kb_cfg.h"

#define RGB_PRESETS       8
#define RGB_PRESET_NAME   15
#define RGB_PRESET_LOOK   18
#define RGB_PRESET_LOOK2  6
#define RGB_PRESET_SCENE  (1 + RGB_PRESET_NAME + RGB_PRESET_LOOK + RGB_PRESET_LOOK2)   /* offset of the scene byte */
#define RGB_PRESET_SIZE   (RGB_PRESET_SCENE + 1)
#define RGB_PRESET_KEEP   0xFFu                    /* scene byte: none stored */
#define RGB_PRESET_V1_SIZE 34
#define RGB_PRESET_V3_SIZE 40
#define RGB_PRESET_BASE   0xE2000u
#define RGB_PRESET_MAGIC  0x5038374Du

extern const uint8_t rgb_preset_look_idx[RGB_PRESET_LOOK];   /* the kb_rgb_t bytes a preset holds */

void rgb_preset_init(const kb_cfg_hal_t *hal);    /* erase / program only inside 0xE2000-0xE3FFF (hal_b91.c) */
int  rgb_preset_get(int slot, uint8_t out[RGB_PRESET_SIZE]);          /* status */
int  rgb_preset_put(int slot, const uint8_t in[RGB_PRESET_SIZE]);     /* status; saves */
int  rgb_preset_apply(int slot, kb_rgb_t *r, kb_rgb2_t *r2);   /* 1 if the slot is used: its look copied in */
int  rgb_preset_name(int slot, char out[RGB_PRESET_NAME + 1]);   /* 1 if used */
int  rgb_preset_step(int cur, int dir);          /* the next used slot after cur (dir +1 / -1, wraps), -1 if none */
int  rgb_preset_handle_report(const uint8_t *rep, uint32_t len);       /* 1 = handled (0x28 / 0x29) */
int  rgb_preset_source(void);                    /* 0 none, 1 A, 2 B */

#endif
