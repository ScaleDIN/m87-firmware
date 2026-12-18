/* M87 2.4 GHz link to the stock USB dongle (first test build). Protocol: docs/DONGLE_PROTOCOL.md (static analysis and
 * emulation of the stock image; this is the first time it runs on hardware).
 *
 * Uses the pairing the stock firmware stored at internal flash 0xFB000 (read only, never written) and the MAC at
 * 0xFF000 (read only). Radio: Telink private 2M, TPLL format, 5-byte access code made from the dongle's link ID.
 * One report per packet: frame type 0x06 + three copies of a 16-byte block (CRC-16/MODBUS), sent with STX2RX; the
 * dongle's ack (frame 0x07, three copies of [0x57][0x82][leds][crc16]) comes within ~400 us. Reports are resent until
 * acked; after 3 misses in a row the channel moves 4 places on (stock's rule). No radio interrupts: polled.
 * NKRO: rf24_nkro_split (as stock). Sleep: main.c idle_sleep.
 * Pairing a new dongle (Fn+R held 3 s, main.c): stock's search and reply (re/emu_pair.py, DONGLE_PROTOCOL.md
 * "Pairing"); the new link ID goes into OUR record at 0xE4000 (hal_b91_pair_hal, guarded), which is read first at
 * start-up; stock's 0xFB000 is only ever read. */
#include "tl_common.h"
#include "drivers.h"

#include "ble_kb.h"
#include "../kb_cfg.h"                           /* kb_cfg_hal_t: the pairing record's flash access */

#define PAIR_ADDR   0xFB000u                     /* stock's pairing record (read only) */
#define MAC_ADDR    0xFF000u                     /* stock's MAC sector (read only) */
#define Q_N         16
#define TRY_GAP_US  1000u                        /* at most one attempt per ms */
#define KEEPALIVE_MS 10u                         /* stock: idle keep-alive when its 1 ms counter passes 9 */
#define WAIT_US     2000u                        /* STX2RX: TX + RX timeout 401 us; give up after 2 ms */
#define DROP_TRIES  3000u                        /* a report nobody acks for ~3 s is dropped */
#define SEARCH_ID   0x4A5B6C71u                  /* stock's fixed pairing access code (0x20013140) */
#define SEARCH_ID5  0x55u
#define SEARCH_MS   60000u                       /* our choice: stock searches until its 60 s idle sleep */
#define PREC_ADDR   0xE4000u                     /* our pairing records: one sector, 32-byte records, newest last */
#define PREC_N      128u

static const signed char chn[16] = {5, 9, 13, 17, 22, 26, 30, 35, 40, 45, 50, 55, 60, 65, 70, 76};  /* +2400 MHz */

typedef struct { uint8_t type, len, data[16]; } entry_t;
static entry_t q[Q_N];
static uint8_t q_head, q_n;

static uint8_t txb[64] __attribute__((aligned(4)));
static uint8_t rxb[2 * 128] __attribute__((aligned(4)));
static uint8_t g_on, g_mac0, g_mac1, g_seq, g_ch, g_miss, g_leds;
static uint32_t g_id, g_last_try, g_last_ack, g_tries;
static uint32_t g_acks;
static uint8_t g_link;                           /* 1 from the first ack until a report goes unacked (dropped) */
/* pairing: g_paired = a link ID to use (ours or stock's); g_search = looking for a new dongle (Fn+R) */
static const kb_cfg_hal_t *g_store;
static uint8_t g_paired, g_search, g_prec_next;
static uint32_t g_kb_id, g_mac_word, g_search_since;
static uint8_t g_pwr_link, g_pwr_search;         /* TX power levels (rf_power_level_e values, as stock's bytes) */
/* diagnostics (cmd 0x2F, read only): what the radio saw */
static uint32_t d_tries, d_rx, d_timeout, d_none, d_crc_ok, d_frame07, d_ack_ok;
static uint8_t d_last[48], d_last_n;
/* Command tunnel: the VIA app talks to the dongle's raw-HID interface (0xFF60) and the dongle forwards each 32-byte
 * command over the air. As stock (emulated, re/emu_tunnel.py): RX dispatch RAM 0x1AAC / table 0x20020098, VIA task
 * 0x2001D318, link task 0x20012A74; state = stock 0x80DCA:
 *   T_IDLE  -- B0 (sum OK) --> T_CMD: the command waits for the main loop (key reports still go out)
 *   T_CMD   -- main loop ran it (rf24_tunnel_reply) --> T_REPLY: every send slot carries the 0x30 reply, key reports
 *              wait, the dongle's plain acks change nothing
 *   T_REPLY -- B2 --> T_DONE: the same packet with sub-type B7 and length 0; stock 0x80CB5 = 3 counts them down
 *   T_DONE  -- after the third, the next frame-07 packet from the dongle --> T_IDLE
 * Tunnel packets never take a report sequence number; ~10 s in a state other than T_IDLE (stock 0x80E62 > 200 ticks
 * of 50 ms) gives up. B1 / B5 / B6 count as acks only. Also as stock (re/emu_tunnel.py, 2026-12-09):
 *   B3 [len 1][1][len + flag]: the PC is asleep -> rf24_host_asleep(); stock deep-sleeps 60 ticks (~3 s) later
 *   B4 [x y z][x + y + z]: three bytes the dongle parks in the keyboard; stock stores them (its config record at
 *      0x8B000, never touched here) and echoes them once as B5 (rf24_b5_packet). B6: stock stores them only. */
enum { T_IDLE, T_CMD, T_REPLY, T_DONE };
#define T_TIMEOUT_MS 10000u
static uint8_t t_state, t_left;                   /* t_left: B7 packets still to send (stock 0x80CB5) */
static uint8_t t_buf[32], t_n;                    /* the command, then in place its reply (stock 0x92424 / 0x80C50) */
static uint32_t t_since;                          /* when the current state began (timeout) */
static uint8_t t_b5[4], t_b5_due;                 /* B4's bytes, echoed once as B5 */
static uint8_t g_host_asleep;                     /* B3: the dongle says the PC sleeps */
static uint8_t d_long[64], d_long_n;              /* the last dongle packet longer than an ack */
static uint32_t d_long_cnt, d_tunnel;
/* Exchange log (diagnostics, cmd 0x2F sub 4): armed by each new tunnel command (B0), then the next LOG_N exchanges,
 * 16 bytes each: [ms u16][channel][rx: 0 nothing, 1 timeout, 2 bad CRC, 3 ok][tx payload 1-6][rx payload 1-6] */
#define LOG_N 128
/* The command tunnel is parked (2026-12-18, docs/DONGLE_PROTOCOL.md "Tunnel parked"): the stock dongle never accepted
 * our replies, reset itself after ~1 s and then typed stray keys. With RF24_TUNNEL 0 a B0 is only an ack (and arms the
 * exchange log); the host tests build the tunnel in (-DRF24_TUNNEL=1) to keep stock's emulated sequence documented. */
#ifndef RF24_TUNNEL
#define RF24_TUNNEL 0
#endif
static uint8_t g_log[LOG_N][16], g_log_n, g_log_on;
static void log_arm(void) { g_log_n = 0; g_log_on = 1; }
static void log_add(int rx, const uint8_t *p)
{
    uint8_t *e;
    uint32_t ms = clock_time() / SYSTEM_TIMER_TICK_1MS;
    if (!g_log_on || g_log_n >= LOG_N) return;
    e = g_log[g_log_n++];
    e[0] = (uint8_t)ms; e[1] = (uint8_t)(ms >> 8); e[2] = g_ch; e[3] = (uint8_t)rx;
    memcpy(&e[4], &txb[6], 6);
    if (p) memcpy(&e[10], &p[6], 6); else memset(&e[10], 0, 6);
}
int rf24_diag_log(uint8_t *out, uint8_t start)   /* [entries logged][start][3 entries from start] */
{
    memset(out, 0, 60);
    out[0] = g_log_n; out[1] = start;
    for (int i = 0; i < 3 && start + i < g_log_n; i++) memcpy(&out[2 + 16 * i], g_log[start + i], 16);
    return 60;
}


uint16_t rf24_crc16(const uint8_t *p, int n)    /* CRC-16/MODBUS (stock RAM 0x1718) */
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (uint16_t)((c & 1) ? (c >> 1) ^ 0xA001 : c >> 1);
    }
    return c;
}

/* the TPLL TX buffer for one report: [dma len][49][0x06][3 x 16-byte block] or [2 x 24-byte block] (len > 8) */
void rf24_build(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1, uint8_t type, uint8_t len, const uint8_t *data)
{
    uint8_t blk[24];
    int bl = len <= 8 ? 16 : 24, copies = len <= 8 ? 3 : 2, el = bl - 6;   /* entry incl. type + len: 10 or 18 */
    uint32_t d = rf_tx_packet_dma_len(50);
    uint16_t c;
    memset(blk, 0, sizeof blk);
    blk[0] = len <= 8 ? 0x01 : 0x0D;
    blk[1] = seq;
    blk[2] = mac0;
    blk[3] = mac1;
    blk[4] = type;
    blk[5] = len;
    memcpy(&blk[6], data, len > 16 ? 16 : len);
    c = rf24_crc16(blk, 4 + el);
    blk[4 + el] = (uint8_t)c;
    blk[5 + el] = (uint8_t)(c >> 8);
    memset(out, 0, 64);
    out[0] = (uint8_t)d; out[1] = (uint8_t)(d >> 8); out[2] = (uint8_t)(d >> 16); out[3] = (uint8_t)(d >> 24);
    out[4] = 49;
    out[5] = 0x06;
    for (int k = 0; k < copies; k++) memcpy(&out[6 + k * bl], blk, bl);
}

/* the dongle's ack in a TPLL RX payload (p = payload, n = its length): 1 + leds, 0 = none */
int rf24_parse_ack(const uint8_t *p, int n, uint8_t *leds)
{
    if (n < 6 || p[0] != 0x07) return 0;
    for (int k = 0; k < 3 && 1 + 5 * k + 5 <= n; k++) {
        const uint8_t *b = &p[1 + 5 * k];
        if (b[0] == 0x57 && b[1] == 0x82 && rf24_crc16(b, 3) == (uint16_t)(b[3] | b[4] << 8)) {
            *leds = b[2];
            return 1;
        }
    }
    return 0;
}

/* Our NKRO report ([modifiers][21 bytes, bit u = usage u]) as stock sends it over the air: a 15-byte bitmap
 * (type 0x27, bit u - 4 = usage u, usages 4..123; stock 0x2001C990) and the boot report (type 0x24) with the
 * modifiers; usages above 123 go into the boot report's key slots (up to 6), so none is lost. */
void rf24_nkro_split(const uint8_t *nk, uint8_t boot[8], uint8_t bitmap[15])
{
    int n = 0;
    memset(boot, 0, 8);
    memset(bitmap, 0, 15);
    boot[0] = nk[0];
    for (int u = 4; u < 168; u++) {
        if (!((nk[1 + (u >> 3)] >> (u & 7)) & 1)) continue;
        if (u <= 123) bitmap[(u - 4) >> 3] |= (uint8_t)(1u << ((u - 4) & 7));
        else if (n < 6) boot[2 + n++] = (uint8_t)u;
    }
}

/* A tunnel packet from the dongle (p = TPLL payload, n = its length): its sub-type, or 0 if it isn't one. Layout
 * (captured 2026-12-06): [07][57][80][8C][sub][len][data][sum][...][crc16 at 42]; crc16 = CRC-16/MODBUS over bytes
 * 1..41. Stock checks sum = low byte of sub + len + data only for B0 (the command; RAM 0x1D38): a B0 with a bad sum
 * is returned as 0x100 (counts as an ack, carries nothing). data / len: B0's command (at most 32 bytes). */
int rf24_parse_tunnel(const uint8_t *p, int n, uint8_t *data, uint8_t *len)
{
    unsigned s = 0;
    int dl;
    if (n < 44 || p[0] != 0x07 || p[1] != 0x57 || p[3] != 0x8C) return 0;
    if (rf24_crc16(&p[1], 41) != (uint16_t)(p[42] | p[43] << 8)) return 0;
    if (p[4] != 0xB0) return p[4] ? p[4] : 0x100;
    dl = p[5];
    if (dl > 32) return 0x100;
    for (int i = 4; i < 6 + dl; i++) s += p[i];
    if ((uint8_t)s != p[6 + dl]) return 0x100;
    memcpy(data, &p[6], dl);
    *len = (uint8_t)dl;
    return 0xB0;
}

/* Everything the tunnel does with a frame-07 packet from the dongle (p = payload, n = length), as stock's RX handler;
 * returns 1 if it was a tunnel packet (stock: it also acks a report in flight) */
int rf24_tunnel_rx(const uint8_t *p, int n)
{
    uint8_t d[32], dl = 0;
    int sub;
    if (n < 1 || p[0] != 0x07) return 0;
    if (t_state == T_DONE && !t_left) t_state = T_IDLE;    /* stock 0x1AF0: after the last B7, any packet ends it */
    sub = rf24_parse_tunnel(p, n, d, &dl);
    if (!sub) return 0;
    d_tunnel++;
    if (sub == 0xB3 && p[6] == 1 && p[7] == (uint8_t)(p[5] + 1)) {   /* stock 0x1D10: [len][flag 1][len + flag] */
        g_host_asleep = 1;
    } else if (sub == 0xB4 && (uint8_t)(p[6] + p[7] + p[8]) == p[9]) {   /* stock 0x1CD0: [len][x y z][x + y + z] */
        memcpy(t_b5, &p[6], 4);
        t_b5_due = 1;
    }
    if (sub == 0xB0 && t_state == T_IDLE) log_arm();
    if (RF24_TUNNEL && sub == 0xB0 && t_state == T_IDLE) {   /* a new command (a repeat while busy changes nothing) */
        memcpy(t_buf, d, dl);                             /* stock copies len bytes, the rest stays as it was */
        t_n = dl;
        t_state = T_CMD;
        t_since = clock_time();
    } else if (sub == 0xB2 && t_state == T_REPLY) {        /* the dongle has our reply */
        t_state = T_DONE;
        t_left = 3;
        t_since = clock_time();
    }
    return 1;
}

/* The tunnel packet to send now instead of a report (T_REPLY: the reply; T_DONE: B7), or 0 */
int rf24_tunnel_packet(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1)
{
    if (t_state != T_REPLY && t_state != T_DONE) return 0;
    rf24_build_reply(out, seq, mac0, mac1, t_buf, t_n);
    if (t_state == T_DONE) {                               /* stock 0x200130C4: sub-type B7, length 0, rest kept */
        if (t_left) t_left--;
        out[10] = 0xB7;
        out[11] = 0;
    }
    return 1;
}

int rf24_tunnel_state(void) { return t_state; }

int rf24_host_asleep(void)                        /* 1 once per B3 */
{
    int r = g_host_asleep;
    g_host_asleep = 0;
    return r;
}

/* B5, stock's answer to B4 (link task 0x20013250): [06][0C][seq][mac0][mac1][B5][04][x y z sum][0 ...]; 1 = built
 * (one is due). Sent once, no ack wanted, no sequence number taken. */
int rf24_b5_packet(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1)
{
    if (!t_b5_due) return 0;
    t_b5_due = 0;
    rf24_build_reply(out, seq, mac0, mac1, t_b5, 4);
    out[10] = 0xB5;
    out[16] = 0;                                  /* no 0x30-style sum after the data: it carries its own */
    return 1;
}

void rf24_tunnel_tick(void)                       /* stock 0x80E62: give up after ~10 s in any state but idle */
{
    if (t_state != T_IDLE && clock_time_exceed(t_since, T_TIMEOUT_MS * 1000u)) t_state = T_IDLE;
}

/* the keyboard's reply (stock 0x20013504, emulated): [len 49][06][0C][seq][mac0][mac1][30][n][data][sum], no CRC */
void rf24_build_reply(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1, const uint8_t *data, uint8_t n)
{
    uint32_t d = rf_tx_packet_dma_len(50);
    unsigned s = 0x30u + n;
    memset(out, 0, 64);
    out[0] = (uint8_t)d; out[1] = (uint8_t)(d >> 8); out[2] = (uint8_t)(d >> 16); out[3] = (uint8_t)(d >> 24);
    out[4] = 49;
    out[5] = 0x06;
    out[6] = 0x0C; out[7] = seq; out[8] = mac0; out[9] = mac1;
    out[10] = 0x30; out[11] = n;
    if (n > 32) n = 32;
    for (int i = 0; i < n; i++) { out[12 + i] = data[i]; s += data[i]; }
    out[12 + n] = (uint8_t)s;
}

/* TX power as stock: bytes 9 (link) and 10 (search) of the MAC sector, read at boot into 0x9289D / 0x9289E and handed
 * straight to its rf_set_power_level (0x20019E98); blank (0xFF) -> 0x12 = +5.7 dBm (VANT) and 0x86 = -8.8 dBm
 * (0x20009F58). This keyboard's bytes are blank. */
uint8_t rf24_tx_level(uint8_t b, int search)
{
    if (b != 0xFF) return b;
    return search ? 0x86u : 0x12u;               /* RF_POWER_N8p78dBm / RF_POWER_P5p68dBm */
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* The search packet (stock's TPLL buffer 0x80B88 in link state 1): [dma][24][02 57 10 02][kb_id][mac_word][0 x 12] */
void rf24_build_search(uint8_t out[64], uint32_t kb_id, uint32_t mac_word)
{
    uint32_t d = rf_tx_packet_dma_len(25);
    memset(out, 0, 64);
    put32(out, d);
    out[4] = 24;
    out[5] = 0x02; out[6] = 0x57; out[7] = 0x10; out[8] = 0x02;
    put32(&out[9], kb_id);
    put32(&out[13], mac_word);
}

/* The dongle's answer to a search (p = TPLL payload, n = its length; stock RAM 0x1B78, which counts offsets from
 * the RX buffer = payload + 5): frame 03, 0x57, 0x80, our mac_word at payload 16 (else it's for another keyboard),
 * the new link ID at payload 12; payload 9 = 0xAA: stock doesn't store it. 1 = ours. */
int rf24_parse_pair_reply(const uint8_t *p, int n, uint32_t mac_word, uint32_t *id, int *nosave)
{
    uint32_t v;
    if (n < 20 || p[0] != 0x03 || p[1] != 0x57 || p[3] != 0x80 || get32(&p[16]) != mac_word) return 0;
    v = get32(&p[12]);
    if (v == 0 || v == 0xFFFFFFFFu) return 0;     /* (stock takes it as it is; these can't be a real link) */
    *id = v;
    *nosave = p[9] == 0xAA;
    return 1;
}

/* Our pairing record (32 bytes, appended in the sector at 0xE4000, newest last):
 * ['R']['F'][1][0][link id][mac_word][kb_id][0 x 14][CRC-16/MODBUS of bytes 0-29, LE] */
void rf24_prec_encode(uint8_t r[32], uint32_t id, uint32_t mac_word, uint32_t kb_id)
{
    uint16_t c;
    memset(r, 0, 32);
    r[0] = 'R'; r[1] = 'F'; r[2] = 1;
    put32(&r[4], id);
    put32(&r[8], mac_word);
    put32(&r[12], kb_id);
    c = rf24_crc16(r, 30);
    r[30] = (uint8_t)c;
    r[31] = (uint8_t)(c >> 8);
}

int rf24_prec_valid(const uint8_t r[32], uint32_t *id)
{
    uint32_t v = get32(&r[4]);
    if (r[0] != 'R' || r[1] != 'F' || r[2] != 1) return 0;
    if (rf24_crc16(r, 30) != (uint16_t)(r[30] | r[31] << 8) || v == 0 || v == 0xFFFFFFFFu) return 0;
    *id = v;
    return 1;
}

/* the newest valid record in our sector: 1 = *id set; g_prec_next = the first blank slot (PREC_N: full) */
int rf24_prec_load(const kb_cfg_hal_t *st, uint32_t *id)
{
    uint8_t r[32];
    int found = 0;
    g_prec_next = PREC_N;
    for (unsigned i = 0; i < PREC_N; i++) {
        int blank = 1;
        st->read(PREC_ADDR + i * 32u, r, 32);
        for (int j = 0; j < 32; j++) if (r[j] != 0xFF) blank = 0;
        if (blank) { g_prec_next = (uint8_t)i; break; }
        if (rf24_prec_valid(r, id)) found = 1;
    }
    return found;
}

/* append a record (erasing the sector when it's full); 0 = written and read back */
int rf24_prec_store(const kb_cfg_hal_t *st, uint32_t id, uint32_t mac_word, uint32_t kb_id)
{
    uint8_t r[32], back[32];
    uint32_t a;
    rf24_prec_encode(r, id, mac_word, kb_id);
    if (g_prec_next >= PREC_N) {
        if (st->erase_sector(PREC_ADDR)) return -1;
        g_prec_next = 0;
    }
    a = PREC_ADDR + g_prec_next * 32u;          /* 32-byte records never cross a 256-byte page */
    g_prec_next++;
    if (st->program(a, r, 32)) return -1;
    st->read(a, back, 32);
    return memcmp(r, back, 32) ? -1 : 0;
}

static void set_access(uint32_t w, uint8_t b)    /* 5-byte access code (0x80140808 + 0x8014080C) */
{
    write_reg32(0x140808, w);
    write_reg8(0x14080c, b);
}

static void use_link(uint32_t id)                /* the access code from a link ID (stock 0x2000F1A4) */
{
    set_access((id & 0xFFFFFF00u) | 0x77u, (uint8_t)id);
}

int rf24_init(const kb_cfg_hal_t *store)
{
    uint8_t rec[32], mac[12];
    uint32_t id = 0;
    g_store = store;
    g_paired = 0;
    if (store && rf24_prec_load(store, &id)) {   /* ours first (a dongle paired with Fn+R) */
        g_paired = 1;
    } else {
        flash_read_page(PAIR_ADDR, sizeof rec, rec);   /* else stock's (read only) */
        id = get32(rec);
        g_paired = !(id == 0xFFFFFFFFu || id == 0 || rec[0x14] != 1);
    }
    g_id = g_paired ? id : 0;
    flash_read_page(MAC_ADDR, sizeof mac, mac);
    g_mac0 = mac[0];
    g_mac1 = mac[1];
    g_mac_word = (get32(mac) & 0xFFFFFFu) | 0x02000000u;   /* stock 0x80DF8 */
    g_kb_id = get32(&mac[4]);                    /* stock reads 4 bytes of a calibration / UID area (0x80C38); the
                                                  * dongle only echoes mac_word, so any stable 4 bytes will do */
    g_pwr_link = rf24_tx_level(mac[9], 0);
    g_pwr_search = rf24_tx_level(mac[10], 1);

    rf_mode_init();
    rf_set_pri_2M_mode();
    write_reg8(0x140805, 5);                     /* stock's differences from the SDK's private-2M set-up */
    write_reg8(0x140c4e, 0x26);
    write_reg8(0x140c20, 0x84);
    write_reg8(0x140c4c, 0x4d);
    if (g_paired) use_link(g_id);
    else set_access(SEARCH_ID, SEARCH_ID5);
    write_reg8(0x140c25, read_reg8(0x140c25) | 0x01);
    write_reg8(0x140c4d, (read_reg8(0x140c4d) & 0xc0) | 0x01);   /* RX pipe 0 only */
    rf_tx_acc_code_pipe_en(0);
    rf_set_power_level((rf_power_level_e)g_pwr_link);   /* not RF_POWER_P0dBm: in this SDK that is an index */
    rf_set_tx_dma(2, 64);
    rf_set_rx_dma(rxb, 1, 128);
    rf_set_rx_timeout(401);                      /* stock: 0x80140A0A = 0x190 */
    write_reg8(0x140a04, 0x70);                  /* stock's set-up (RAM 0x16D8 / 0x16E8): TX settle, 0x140A0C */
    write_reg8(0x140a0c, 0x54);
    rf_set_irq_mask(FLD_RF_IRQ_RX | FLD_RF_IRQ_TX | FLD_RF_IRQ_RX_TIMEOUT);   /* status only: the PLIC line stays off */
    g_on = 1;
    if (g_paired) {                              /* find the dongle now: one harmless "all released" report */
        static const uint8_t none[8] = {0};
        rf24_push(0x24, none, 8);
    }
    return 0;                                    /* on even without a pairing: Fn+R can pair one */
}

/* Fn+R held: look for a dongle on stock's pairing address for up to SEARCH_MS */
void rf24_pair_start(void)
{
    if (!g_on) return;
    g_search = 1;
    g_search_since = clock_time();
    q_n = 0;
    t_state = T_IDLE;
    g_link = 0;
    g_miss = 0;
    g_tries = 0;
    set_access(SEARCH_ID, SEARCH_ID5);
    rf_set_power_level((rf_power_level_e)g_pwr_search);   /* stock searches at low power (0x20013290) */
}

static void search_end(void)                     /* gave up: back to the old pairing, if any */
{
    g_search = 0;
    rf_set_power_level((rf_power_level_e)g_pwr_link);
    if (g_paired) use_link(g_id);
}

static void paired(uint32_t id, int nosave)
{
    static const uint8_t none[8] = {0};
    uint32_t old;
    int ours = g_store && rf24_prec_load(g_store, &old) && old == id;
    if (!nosave && !ours && g_store) (void)rf24_prec_store(g_store, id, g_mac_word, g_kb_id);
    g_id = id;
    g_paired = 1;
    g_search = 0;
    rf_set_power_level((rf_power_level_e)g_pwr_link);   /* stock 0x200134E0 */
    use_link(id);
    g_link = 1;                                  /* stock: linked (state 3) at once */
    g_last_ack = clock_time();
    rf24_push(0x24, none, 8);
}

int rf24_searching(void) { return g_search; }

int rf24_push(uint8_t type, const uint8_t *data, uint8_t len)
{
    entry_t *e;
    if (!g_on || !g_paired || g_search) return -1;
    if (q_n >= Q_N) return 1;                    /* full: try again later */
    e = &q[(q_head + q_n) % Q_N];
    e->type = type;
    e->len = len > 16 ? 16 : len;
    memcpy(e->data, data, e->len);
    q_n++;
    return 0;
}

/* SIGNAL widget: running average of the dongle's packets (x8 fixed point, 1/8 per packet) */
static int32_t g_rssi8;
void rf24_rssi_add(int dbm)
{
    if (dbm >= 0 || dbm < -127) return;
    g_rssi8 = g_rssi8 ? g_rssi8 + dbm - g_rssi8 / 8 : dbm * 8;
}
int rf24_rssi(void)
{
    int r = (int)(g_rssi8 / 8);
    if (!rf24_linked() || g_search || !r) return 0;
    return r < -127 ? -127 : r > -1 ? -1 : r;
}

int rf24_linked(void)
{
    return g_on && g_link;
}

int rf24_queued(void) { return q_n; }

int rf24_state(void)                             /* BLE_ST_*: for the LINK widget */
{
    if (!g_on) return BLE_ST_OFF;
    if (g_search) return BLE_ST_PAIRING;
    return rf24_linked() ? BLE_ST_CONNECTED : BLE_ST_WAITING;
}

uint8_t rf24_leds(void) { return rf24_linked() ? g_leds : 0; }

/* Stock's idle keep-alive (link task 0x20012C48, docs/DONGLE_PROTOCOL.md "Idle keep-alive"): with the queue empty and
 * nothing in flight, once its 1 ms tick counter 0x80E65 passes 9, stock queues type 0, len 1, data 00. The dongle can
 * only talk in the slot after one of our packets, so this is what lets it answer within ~10 ms. 1 = queue one now. */
int rf24_keepalive_due(int queued, int tunnel, uint32_t last_send, uint32_t now)
{
    return !queued && !tunnel && (uint32_t)(now - last_send) >= KEEPALIVE_MS * SYSTEM_TIMER_TICK_1MS;
}

int rf24_diag_long(uint8_t *out)   /* [count u32][len][53 bytes of the raw RX buffer][tunnel state][tunnel packets] */
{
    out[0] = (uint8_t)d_long_cnt; out[1] = (uint8_t)(d_long_cnt >> 8);
    out[2] = (uint8_t)(d_long_cnt >> 16); out[3] = (uint8_t)(d_long_cnt >> 24);
    out[4] = d_long_n;
    memcpy(&out[5], d_long, 53);
    out[58] = t_state;
    out[59] = (uint8_t)d_tunnel;
    return 60;
}

/* One packet out of txb (stock's send routine RAM 0x52EC: STX2RX, ~400 us for the answer); the RX buffer if a
 * packet with a good CRC came back, else 0. Counts for the diagnostics. */
static uint8_t *txrx(void)
{
    uint32_t t0;
    uint16_t st;
    uint8_t *ok = 0;
    rf_set_tx_rx_off();
    rf_clr_irq_status(FLD_RF_IRQ_ALL);
    rf_set_chn(chn[g_ch]);
    write_reg8(0x140a16, 0x29);                  /* stock's send routine sets these every time */
    write_reg8(0x140828, 0x80);
    write_reg8(0x140a02, 0x45);
    d_tries++;
    rf_start_stx2rx(txb, stimer_get_tick());
    t0 = clock_time();
    do {
        st = rf_get_irq_status(FLD_RF_IRQ_RX | FLD_RF_IRQ_RX_TIMEOUT);
    } while (!st && !clock_time_exceed(t0, WAIT_US));
    if (st & FLD_RF_IRQ_RX) {
        uint8_t *p = rf_get_rx_packet_addr(2, 128, rxb);
        d_rx++;
        d_last_n = sizeof d_last;
        memcpy(d_last, p, sizeof d_last);
        if (rf_pri_tpll_packet_crc_ok(p)) {
            int n = p[4] & 0x3f;
            d_crc_ok++;
            if (n > 16) {                        /* longer than an ack: keep it for cmd 0x2F sub 3 */
                d_long_cnt++;
                d_long_n = (uint8_t)(n + 5);
                memcpy(d_long, p, sizeof d_long);
            }
            if (p[5] == 0x07) d_frame07++;
            ok = p;
            rf24_rssi_add(rf_get_latched_rssi());
            log_add(3, p);
        } else {
            log_add(2, p);
        }
    } else if (st & FLD_RF_IRQ_RX_TIMEOUT) {
        d_timeout++;
        log_add(1, 0);
    } else {
        d_none++;
        log_add(0, 0);
    }
    rf_clr_irq_status(FLD_RF_IRQ_ALL);
    rf_set_tx_rx_off();
    return ok;
}

static void search_poll(void)                    /* Fn+R: stock's link state 1 */
{
    uint8_t *p;
    uint32_t id;
    int nosave;
    if (clock_time_exceed(g_search_since, SEARCH_MS * 1000u)) { search_end(); return; }
    if (!clock_time_exceed(g_last_try, TRY_GAP_US)) return;
    g_last_try = clock_time();
    rf24_build_search(txb, g_kb_id, g_mac_word);
    p = txrx();
    if (p && rf24_parse_pair_reply(&p[5], p[4] & 0x3f, g_mac_word, &id, &nosave)) {
        paired(id, nosave);
        return;
    }
    if (++g_miss >= 3) {                         /* the same hop rule as reports */
        g_miss = 0;
        g_ch = (uint8_t)((g_ch + 4) & 15);
    }
}

void rf24_poll(void)
{
    const entry_t *e = 0;
    uint8_t *p;
    int acked = 0, tunnel;
    if (!g_on) return;
    if (g_search) { search_poll(); return; }
    if (!g_paired) return;
    rf24_tunnel_tick();
    tunnel = t_state == T_REPLY || t_state == T_DONE;     /* stock: reports wait while the reply / B7 goes out */
    if (rf24_keepalive_due(q_n, tunnel, g_last_try, clock_time())) {   /* stock's 10 ms idle keep-alive */
        static const uint8_t zero = 0;
        rf24_push(0x00, &zero, 1);
    }
    if (!tunnel && clock_time_exceed(g_last_try, TRY_GAP_US) && rf24_b5_packet(txb, g_seq, g_mac0, g_mac1)) {
        g_last_try = clock_time();                       /* B5: one shot in its own send slot */
        p = txrx();
        if (p) (void)rf24_tunnel_rx(&p[5], p[4] & 0x3f);
        return;
    }
    if ((!q_n && !tunnel) || !clock_time_exceed(g_last_try, TRY_GAP_US)) return;
    g_last_try = clock_time();
    if (tunnel) {
        rf24_tunnel_packet(txb, g_seq, g_mac0, g_mac1);
    } else {
        e = &q[q_head];
        rf24_build(txb, g_seq, g_mac0, g_mac1, e->type, e->len, e->data);
    }

    p = txrx();
    if (p) {
        int n = p[4] & 0x3f;
        uint8_t leds;
        if (rf24_tunnel_rx(&p[5], n)) {          /* (also ends the B7 phase, before the ack check, as stock) */
            acked = 1;                           /* stock: a tunnel packet acks a report in flight */
        } else if (rf24_parse_ack(&p[5], n, &leds)) {
            g_leds = leds;
            acked = 1;
            d_ack_ok++;
        }
    }

    if (acked) {
        g_miss = 0;
        g_link = 1;
        g_last_ack = clock_time();
        g_acks++;
        if (tunnel) return;                      /* tunnel packets keep their state and take no sequence number */
        q_head = (uint8_t)((q_head + 1) % Q_N);
        q_n--;
        g_seq++;
        g_tries = 0;
        return;
    }
    if (++g_miss >= 3) {                         /* stock: 3 misses in a row -> 4 channels on */
        g_miss = 0;
        g_ch = (uint8_t)((g_ch + 4) & 15);
    }
    if (tunnel) return;                          /* the tunnel gives up on its own timeout */
    if (++g_tries >= DROP_TRIES) {               /* no dongle answering: don't keep a stale report forever */
        g_tries = 0;
        q_head = (uint8_t)((q_head + 1) % Q_N);
        q_n--;
        g_link = 0;                              /* the dongle is gone (unplugged, out of range) */
    }
}

/* diagnostics reply (60 bytes max): [on][ch][seq][miss][q_n][linked][id u32][tries u32][rx u32][timeout u32]
 * [none u32][crc_ok u32][frame07 u32][ack_ok u32][last rx: 26 bytes] */
int rf24_diag(uint8_t *out)
{
    uint32_t v[8] = {d_tries, d_rx, d_timeout, d_none, d_crc_ok, d_frame07, d_ack_ok, 0};
    out[0] = g_on; out[1] = g_ch; out[2] = g_seq; out[3] = g_miss; out[4] = q_n; out[5] = (uint8_t)rf24_linked();
    out[6] = (uint8_t)g_id; out[7] = (uint8_t)(g_id >> 8); out[8] = (uint8_t)(g_id >> 16); out[9] = (uint8_t)(g_id >> 24);
    for (int i = 0; i < 7; i++) {
        out[10 + 4 * i] = (uint8_t)v[i]; out[11 + 4 * i] = (uint8_t)(v[i] >> 8);
        out[12 + 4 * i] = (uint8_t)(v[i] >> 16); out[13 + 4 * i] = (uint8_t)(v[i] >> 24);
    }
    memcpy(&out[38], d_last, 22);
    return 60;
}

/* The command the dongle forwarded (VIA's 32 bytes, zero-padded), for the main loop: 1 = cmd filled, then answer
 * with rf24_tunnel_reply (stock's VIA task 0x2001D318 answers in place and moves to state 2) */
int rf24_tunnel_take(uint8_t cmd[32])
{
    if (t_state != T_CMD) return 0;
    memcpy(cmd, t_buf, 32);
    return 1;
}

void rf24_tunnel_reply(const uint8_t rep[32])
{
    if (t_state != T_CMD) return;
    memcpy(t_buf, rep, 32);                      /* the reply goes out with the command's length (stock 0x80C50) */
    t_state = T_REPLY;
    t_since = clock_time();
}
