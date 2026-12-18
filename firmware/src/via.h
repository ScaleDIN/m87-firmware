#ifndef VIA_H
#define VIA_H
/* via - the VIA app's raw-HID protocol (usevia.app), so the keymap can be changed there as on a QMK / VIA keyboard
 * (portable C99, host-tested in firmware/host/test_via.py).
 *
 * USB: its own interface (usb_dev.c interface 4: usage page 0xFF60, usage 0x61, 32-byte reports, no report id), as
 * the stock firmware has one; the OTA interface stays interface 0. Reports are 32 bytes, answered in place.
 * VIA protocol 12 (current QMK keycodes on the wire). The matrix is 8 x 15 (key index = row * 15 + col), 2 layers.
 *
 * Keycodes: ours are the stock firmware's (kb_core.h), translated on the wire:
 *   ours 0x5F10 (Fn) / 0x5101  <->  MO(1) 0x5221
 *   ours 0 on the Fn layer ("use the base key")  <->  KC_TRNS 0x0001;  ours 0 on the base layer  <->  KC_NO 0x0000
 *   ours 0x7F00 + n (vendor: 2.4 GHz, BT 1-3, Win lock, presets, LCD pages, Mac/Win, battery, LCD)  <->  QK_KB_n 0x7E00 + n
 *   the rest (HID 0x04-0xA4, media 0xA8-0xB5, modifiers 0xE0-0xE7, RGB 0x7820-0x782A, QK_BOOT 0x7C00) unchanged
 *   (QK_BOOT does what it does here: held 3 s, settings back to defaults; there is no bootloader to jump to).
 * A keycode we don't support is ignored (VIA shows the old one again when it reads the keymap back).
 * Changes are live at once and saved KB_CFG_PAGE_SAVE_MS after the last one (one flash write per editing burst).
 *
 * Commands: 0x01 protocol version, 0x02 / 0x03 keyboard value (uptime, layout options, switch matrix = VIA's key
 * tester, firmware version), 0x04 / 0x05 get / set keycode, 0x06 keymap back to defaults, 0x07-0x09 custom value
 * on channel 3 (lighting: 1 brightness 0-255, 2 effect 0-7, 3 speed 0-4, 4 colour hue + saturation), 0x11 layer
 * count, 0x12 / 0x13 keymap buffer, 0x0C / 0x0D macros: none. 0x0A (EEPROM reset) and 0x0B (bootloader jump) are
 * accepted and do nothing. Anything else: byte 0 = 0xFF (unhandled), as QMK. */
#include <stdint.h>

#define VIA_REPORT       32u
#define VIA_PROTOCOL     0x000Cu
#define VIA_ROWS         8u
#define VIA_COLS         15u
#define VIA_LAYERS       2u

/* one report from the host; rep is changed in place into the reply (always sent back, 32 bytes) */
void via_handle(uint8_t rep[VIA_REPORT], uint32_t now_ms);
/* our keycode <-> the wire's (layer: where it sits) */
uint16_t via_to_wire(uint16_t code, int layer);
int      via_from_wire(uint16_t wire, int layer, uint16_t *code);   /* 1 = we support it */

#endif
