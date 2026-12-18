/* via.c - see via.h */
#include <string.h>
#include "via.h"
#include "kb_cfg.h"
#include "kb_core.h"
#include "rgb_core.h"

#define W_TRNS   0x0001u
#define W_MO1    0x5221u
#define W_KB0    0x7E00u
#define OUR_VEND 0x7F00u
#define N_VEND   14u

enum { ID_PROTO = 0x01, ID_GET_VALUE, ID_SET_VALUE, ID_GET_KEY, ID_SET_KEY, ID_RESET_KEYMAP, ID_CUSTOM_SET,
       ID_CUSTOM_GET, ID_CUSTOM_SAVE, ID_EEPROM_RESET, ID_BOOTLOADER, ID_MACRO_COUNT, ID_MACRO_SIZE,
       ID_MACRO_GET, ID_MACRO_SET, ID_MACRO_RESET, ID_LAYER_COUNT, ID_GET_BUFFER, ID_SET_BUFFER,
       ID_UNHANDLED = 0xFF };
enum { V_UPTIME = 1, V_LAYOUT, V_MATRIX, V_FIRMWARE, V_INDICATION };
#define CH_RGB 3u                                /* VIA's qmk_rgb_matrix channel */

uint16_t via_to_wire(uint16_t code, int layer)
{
    if (code == 0) return layer ? W_TRNS : 0;
    if (code == KB_CODE_FN || code == KB_CODE_MO1) return W_MO1;
    if (code >= OUR_VEND && code < OUR_VEND + N_VEND) return (uint16_t)(W_KB0 + (code - OUR_VEND));
    return code;
}

int via_from_wire(uint16_t wire, int layer, uint16_t *code)
{
    uint16_t c = wire;
    (void)layer;
    if (wire == W_TRNS || wire == 0) c = 0;
    else if (wire == W_MO1) c = KB_CODE_FN;
    else if (wire >= W_KB0 && wire < W_KB0 + N_VEND) c = (uint16_t)(OUR_VEND + (wire - W_KB0));
    if (!kb_code_known(c)) return 0;
    *code = c;
    return 1;
}

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void put_be16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put_be32(uint8_t *p, uint32_t v) { put_be16(p, v >> 16); put_be16(p + 2, v); }

/* byte offset in VIA's keymap buffer (layer, row, col, 2 bytes each, big-endian) -> layer and key index */
static int buf_key(uint32_t off, int *layer, int *idx)
{
    uint32_t k = off / 2u;
    if (k >= VIA_LAYERS * VIA_ROWS * VIA_COLS) return 0;
    *layer = (int)(k / (VIA_ROWS * VIA_COLS));
    *idx = (int)(k % (VIA_ROWS * VIA_COLS));
    return 1;
}

static void rgb_value(uint8_t *d, int set, uint32_t now_ms)   /* d = rep + 1: [channel][value id][values] */
{
    kb_rgb_t r = kb_cfg_live()->rgb;
    switch (d[1]) {                              /* d: [value id][values...] */
    case 1: if (set) r.bright = d[2]; else d[2] = r.bright; break;
    case 2: if (set) { if (d[2] < RGB_EFFECTS) r.effect = d[2]; } else d[2] = r.effect; break;
    case 3: if (set) { if (d[2] < RGB_SPEEDS) r.speed = d[2]; } else d[2] = r.speed; break;
    case 4: if (set) { r.hue = d[2]; r.sat = d[3]; } else { d[2] = r.hue; d[3] = r.sat; } break;
    default: d[-1] = ID_UNHANDLED; return;
    }
    if (set) {
        r.flags |= RGB_FLAG_ON;                  /* changing the look turns the lights on */
        kb_cfg_set_rgb(&r, 0, now_ms);
    }
}

void via_handle(uint8_t rep[VIA_REPORT], uint32_t now_ms)
{
    const kb_settings_t *s = kb_cfg_live();
    uint8_t *d = rep + 1;
    switch (rep[0]) {
    case ID_PROTO:
        put_be16(rep + 1, VIA_PROTOCOL);
        break;
    case ID_GET_VALUE:
        if (rep[1] == V_UPTIME) put_be32(rep + 2, now_ms);
        else if (rep[1] == V_LAYOUT) put_be32(rep + 2, 0);
        else if (rep[1] == V_FIRMWARE) put_be32(rep + 2, KB_CFG_PROTO);
        else if (rep[1] == V_MATRIX) {           /* VIA's key tester: 2 bytes per row, bit = column */
            uint8_t bits[15];
            kb_core_keys(bits);                  /* bit idx = row * 15 + col, rows 0-6 */
            for (uint32_t row = 0; row < VIA_ROWS; row++) {
                uint32_t v = 0;
                for (uint32_t col = 0; col < VIA_COLS; col++) {
                    uint32_t i = row * VIA_COLS + col;
                    if (i < 15u * 8u && (bits[i >> 3] >> (i & 7)) & 1) v |= 1u << col;
                }
                put_be16(rep + 2 + 2 * row, v);
            }
        } else rep[0] = ID_UNHANDLED;
        break;
    case ID_SET_VALUE:
        if (rep[1] != V_LAYOUT && rep[1] != V_INDICATION) rep[0] = ID_UNHANDLED;
        break;
    case ID_GET_KEY:
    case ID_SET_KEY: {
        uint32_t layer = rep[1], row = rep[2], col = rep[3];
        if (layer >= VIA_LAYERS || row >= VIA_ROWS || col >= VIA_COLS) { put_be16(rep + 4, 0); break; }
        if (rep[0] == ID_SET_KEY) {
            uint16_t c;
            if (via_from_wire(be16(rep + 4), (int)layer, &c)) kb_cfg_set_key((int)layer, (int)(row * VIA_COLS + col), c, now_ms);
        }
        put_be16(rep + 4, via_to_wire(s->keymap[layer][row * VIA_COLS + col], (int)layer));
        break;
    }
    case ID_RESET_KEYMAP:
        kb_cfg_reset_keymap(now_ms);
        break;
    case ID_CUSTOM_SET:
    case ID_CUSTOM_GET:
        if (rep[1] != CH_RGB) { rep[0] = ID_UNHANDLED; break; }
        rgb_value(d, rep[0] == ID_CUSTOM_SET, now_ms);   /* d[1] = value id */
        break;
    case ID_CUSTOM_SAVE:                         /* changes are saved after the quiet time anyway */
        if (rep[1] != CH_RGB) rep[0] = ID_UNHANDLED;
        break;
    case ID_EEPROM_RESET:                        /* not here: the settings page / Fn+Esc do that */
    case ID_BOOTLOADER:                          /* never: there is no bootloader, only the updater */
    case ID_MACRO_RESET:
        break;
    case ID_MACRO_COUNT:
        rep[1] = 0;
        break;
    case ID_MACRO_SIZE:
        put_be16(rep + 1, 0);
        break;
    case ID_LAYER_COUNT:
        rep[1] = VIA_LAYERS;
        break;
    case ID_GET_BUFFER:
    case ID_SET_BUFFER: {
        uint32_t off = be16(rep + 1), n = rep[3];
        if (n > VIA_REPORT - 4u) n = VIA_REPORT - 4u;
        for (uint32_t i = 0; i + 1 < n; i += 2) {
            int layer, idx;
            if (!buf_key(off + i, &layer, &idx)) { put_be16(rep + 4 + i, 0); continue; }
            if (rep[0] == ID_SET_BUFFER) {
                uint16_t c;
                if (via_from_wire(be16(rep + 4 + i), layer, &c)) kb_cfg_set_key(layer, idx, c, now_ms);
            }
            put_be16(rep + 4 + i, via_to_wire(s->keymap[layer][idx], layer));
        }
        break;
    }
    default:
        rep[0] = ID_UNHANDLED;
        break;
    }
}
