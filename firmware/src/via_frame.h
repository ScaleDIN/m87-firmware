#ifndef VIA_FRAME_H
#define VIA_FRAME_H
/* via_frame - the settings page's commands inside VIA's 32-byte raw-HID packets (portable C99, host-tested in
 * firmware/host/test_via_frame.py).
 *
 * Why: through the stock 2.4 GHz dongle the host can only reach the keyboard via VIA's interface (usage page 0xFF60,
 * 32-byte packets, rf24.c command tunnel); the page's commands are 64-byte reports ([5][cmd][len][0][payload <= 60]).
 * The same framing also works on the keyboard's own USB VIA interface (interface 4), which lets it be tried over a
 * cable. usevia.app never sends id 0xF5 (QMK answers unknown ids with 0xFF, as via.c does).
 *
 * A command travels as the message [cmd][len][payload], a reply as [cmd][len][payload] too (the report's byte 3,
 * always 0, is left out). Each piece is one VIA packet, answered in place:
 *   host -> [F5][op][30 bytes]
 *     op 0x00-0x02 (| 0x80 on the last piece): command piece n, in order from 0 (piece 0 starts a new command)
 *     op 0x40-0x42: fetch reply piece n again / the next one
 *   dev  -> [F5][n][0 ...]                   a command piece taken (not the last)
 *           [F5][n | 0x80 if last][30 bytes]   reply piece n (the answer to the last command piece is reply piece 0)
 *           [F5][0x80][00 00 ...]             the command has no reply (message cmd 0, len 0)
 *           [F5][0xFF][error]                 VIAF_E_*: nothing was run
 * Commands that stream several replies (flash readout) or update the firmware are refused by the caller. */
#include <stdint.h>

#define VIAF_ID        0xF5u
#define VIAF_PIECE     30u
#define VIAF_MSG       62u                       /* cmd + len + up to 60 payload bytes */

enum { VIAF_E_ORDER = 1, VIAF_E_LEN = 2, VIAF_E_REFUSED = 3, VIAF_E_FETCH = 4, VIAF_E_OP = 5 };

/* one VIA packet with rep[0] == VIAF_ID. Returns 0: rep is now the answer. Returns 1: a whole command is in cmd
 * ([5][cmd][len][0][payload], 64 bytes): run it, then call via_frame_answer with its reply. */
int  via_frame_in(uint8_t rep[32], uint8_t cmd[64]);
/* the answer to the command's last piece: reply = the command's 64-byte report reply, or 0 for none;
 * err = VIAF_E_REFUSED (not run here) or 0 */
void via_frame_answer(uint8_t rep[32], const uint8_t *reply, int err);

#endif
