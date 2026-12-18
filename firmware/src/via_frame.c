/* via_frame.c - see via_frame.h */
#include <string.h>
#include "via_frame.h"

static uint8_t g_in[VIAF_PIECE * 3], g_next;     /* the command being collected; the piece expected next */
static uint8_t g_out[VIAF_PIECE * 3], g_out_n;   /* the last reply message */

static void error(uint8_t rep[32], int e)
{
    memset(rep + 1, 0, 31);
    rep[1] = 0xFF;
    rep[2] = (uint8_t)e;
    g_next = 0;
}

static void piece(uint8_t rep[32], unsigned n)   /* reply piece n into rep */
{
    unsigned pieces = g_out_n ? (g_out_n + VIAF_PIECE - 1u) / VIAF_PIECE : 1u;
    if (n >= pieces) { error(rep, VIAF_E_FETCH); return; }
    rep[1] = (uint8_t)(n | (n + 1u == pieces ? 0x80u : 0u));
    memcpy(rep + 2, g_out + n * VIAF_PIECE, VIAF_PIECE);
}

int via_frame_in(uint8_t rep[32], uint8_t cmd[64])
{
    unsigned op = rep[1], n = op & 0x3Fu, total;
    if (op & 0x40u) {                            /* fetch */
        if (op & 0x80u || n > 2u) { error(rep, VIAF_E_OP); return 0; }
        piece(rep, n);
        return 0;
    }
    if (n > 2u) { error(rep, VIAF_E_OP); return 0; }
    if (n == 0) g_next = 0;
    if (n != g_next) { error(rep, VIAF_E_ORDER); return 0; }
    memcpy(g_in + n * VIAF_PIECE, rep + 2, VIAF_PIECE);
    g_next = (uint8_t)(n + 1u);
    if (!(op & 0x80u)) {
        memset(rep + 1, 0, 31);
        rep[1] = (uint8_t)n;
        return 0;
    }
    g_next = 0;
    total = 2u + g_in[1];
    if (g_in[1] > 60u || total > (n + 1u) * VIAF_PIECE || total <= n * VIAF_PIECE) {   /* last piece must be needed */
        error(rep, VIAF_E_LEN);
        return 0;
    }
    memset(cmd, 0, 64);
    cmd[0] = 5;
    cmd[1] = g_in[0];
    cmd[2] = g_in[1];
    memcpy(cmd + 4, g_in + 2, g_in[1]);
    return 1;
}

void via_frame_answer(uint8_t rep[32], const uint8_t *reply, int err)
{
    if (err) { error(rep, err); return; }
    memset(g_out, 0, sizeof g_out);
    g_out_n = 0;
    if (reply) {
        uint8_t len = reply[2] > 60u ? 60u : reply[2];
        g_out[0] = reply[1];
        g_out[1] = len;
        memcpy(g_out + 2, reply + 4, len);
        g_out_n = (uint8_t)(2u + len);
    }
    piece(rep, 0);
}
