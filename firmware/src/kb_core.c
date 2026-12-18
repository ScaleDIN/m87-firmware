/* kb_core.c - portable keyboard logic: debounce, layers, 6KRO and NKRO reports, media keys, encoder.
 * No chip code: built for the B91 and for the host simulator (firmware/host/kb_sim.c). */
#include <string.h>
#include "kb_core.h"
#include "rgb_core.h"

#define KQ_LEN KB_QUEUE_LEN                /* report queues; on overflow the newest entry is replaced */

static uint8_t  db_state[KB_COLS];         /* debounced: bit r = key (r, c) down */
static uint8_t  db_count[KB_KEYS];         /* consecutive scans that disagreed with db_state */
static uint8_t  db_hold[KB_KEYS];          /* scans left in which the key's input is ignored (after a press) */
static uint16_t active[KB_KEYS];           /* code each key pressed with (release uses the same code) */
static uint32_t press_seq[KB_KEYS];        /* press order: 6KRO keeps the oldest six, media the newest */
static uint32_t seq;
static uint32_t presses;                   /* typing keys pressed (status page: WPM, keys today) */

static const kb_settings_t *set;

static uint8_t  enc_prev, enc_rest, enc_have_prev;
static int8_t   enc_acc;

static uint8_t  kq[KQ_LEN][8], kq_last[8];
static int      kq_head, kq_n;
static uint8_t  nq[KQ_LEN][KB_NKRO_LEN], nq_last[KB_NKRO_LEN];
static int      nq_head, nq_n;
static uint16_t cq[KQ_LEN], cq_last;
static int      cq_head, cq_n;
static uint16_t vq[8];
static int      vq_head, vq_n;

/* ---------------------------------------------------------------- keycodes */
uint16_t kb_consumer_usage(uint16_t code)
{
    static const uint16_t map[] = {        /* QMK KC_MUTE (0xA8) .. KC_WWW_HOME (0xB5) */
        0x00E2, 0x00E9, 0x00EA, 0x00B5, 0x00B6, 0x00B7, 0x00CD, /* mute vol+ vol- next prev stop play */
        0x0183, 0x00B8, 0x018A, 0x0192, 0x0194, 0x0221, 0x0223, /* msel eject mail calc mycomputer search home */
    };
    if (code >= 0xA8 && code <= 0xB5) {
        return map[code - 0xA8];
    }
    return 0;
}

int kb_code_known(uint16_t code)
{
    return code == 0 || (code >= 0x04 && code <= 0xA4) || (code >= 0xA8 && code <= 0xB5) ||
           (code >= 0xE0 && code <= 0xE7) || code == KB_CODE_FN || code == KB_CODE_MO1 ||
           (code >= 0x7820 && code <= 0x782A) || code == KB_CODE_RESET || (code >= 0x7F00 && code <= 0x7F0D);
}

void kb_settings_defaults(kb_settings_t *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->keymap, kb_default_keymap, sizeof s->keymap);
    s->knob_presses = 1;
    rgb_defaults(&s->rgb);
    lcd_screen_defaults(&s->screen);
    rgb2_defaults(&s->rgb2, &s->rgb);
}

void kb_settings_fixup(kb_settings_t *s)
{
    if (s->rgb.ver == 0) rgb_defaults(&s->rgb);    /* zeros from before v0.8 */
    if (s->rgb2.ver == 0) rgb2_defaults(&s->rgb2, &s->rgb);   /* records from before the second RGB block */
}

int kb_settings_check(const kb_settings_t *s)
{
    for (int i = 0; i < KB_LAYERS * KB_KEYS; i++) {
        if (!kb_code_known(s->keymap[i / KB_KEYS][i % KB_KEYS])) return i;
    }
    if (s->knob_presses < 1 || s->knob_presses > KB_KNOB_MAX) return 240;
    if (s->knob_reverse > 1) return 241;
    if (s->lcd_page > KB_LCD_PAGE_ANIM2) return 243;
    if (s->lcd_flags & ~KB_LCD_NO_BOOT_ANIM) return 244;
    if (s->lcd_delay_ms && (s->lcd_delay_ms < 10 || s->lcd_delay_ms > 2000)) return 245;
    if (s->kb_flags & ~KB_FLAGS_ALL) return 246;
    {
        int b = rgb_check(&s->rgb);
        if (b >= 0) return 247 + b;
    }
    {
        int b = lcd_screen_check(&s->screen);
        if (b >= 0) return 512 + b;
    }
    {
        int b = rgb2_check(&s->rgb2);
        if (b >= 0) return 1024 + b;
    }
    return -1;
}

static int is_fn(uint16_t code) { return code == KB_CODE_FN || code == KB_CODE_MO1; }
static int is_mod(uint16_t code) { return code >= 0xE0 && code <= 0xE7; }
static int is_key(uint16_t code) { return code >= 0x04 && code <= 0xA4; }

int kb_core_fn_active(void)
{
    for (int i = 0; i < KB_KEYS; i++) {
        if (is_fn(active[i])) return 1;
    }
    return 0;
}

int kb_core_code_held(uint16_t code)
{
    for (int i = 0; i < KB_KEYS; i++) {
        if (active[i] == code && code) return 1;
    }
    return 0;
}

void kb_core_keys(uint8_t bitmap[15])
{
    memset(bitmap, 0, 15);
    for (int i = 0; i < 7 * KB_COLS; i++) {
        if (kb_core_key_down(i)) bitmap[i >> 3] |= (uint8_t)(1u << (i & 7));
    }
}

/* ---------------------------------------------------------------- queues */
static void kq_push(const uint8_t rep[8])
{
    if (memcmp(rep, kq_last, 8) == 0) return;
    memcpy(kq_last, rep, 8);
    if (kq_n == KQ_LEN) {                  /* full: newest wins, so the final state is never lost */
        memcpy(kq[(kq_head + kq_n - 1) % KQ_LEN], rep, 8);
        return;
    }
    memcpy(kq[(kq_head + kq_n) % KQ_LEN], rep, 8);
    kq_n++;
}

static void nq_push(const uint8_t rep[KB_NKRO_LEN])
{
    if (memcmp(rep, nq_last, KB_NKRO_LEN) == 0) return;
    memcpy(nq_last, rep, KB_NKRO_LEN);
    if (nq_n == KQ_LEN) {
        memcpy(nq[(nq_head + nq_n - 1) % KQ_LEN], rep, KB_NKRO_LEN);
        return;
    }
    memcpy(nq[(nq_head + nq_n) % KQ_LEN], rep, KB_NKRO_LEN);
    nq_n++;
}

static void cq_push(uint16_t u)
{
    if (u == cq_last) return;
    cq_last = u;
    if (cq_n == KQ_LEN) {
        cq[(cq_head + cq_n - 1) % KQ_LEN] = u;
        return;
    }
    cq[(cq_head + cq_n) % KQ_LEN] = u;
    cq_n++;
}

int kb_core_pop_keyboard(uint8_t rep[8])
{
    if (!kq_n) return 0;
    memcpy(rep, kq[kq_head], 8);
    kq_head = (kq_head + 1) % KQ_LEN;
    kq_n--;
    return 1;
}

int kb_core_pop_nkro(uint8_t rep[KB_NKRO_LEN])
{
    if (!nq_n) return 0;
    memcpy(rep, nq[nq_head], KB_NKRO_LEN);
    nq_head = (nq_head + 1) % KQ_LEN;
    nq_n--;
    return 1;
}

void kb_core_current_keyboard(uint8_t rep[8]) { memcpy(rep, kq_last, 8); }
void kb_core_current_nkro(uint8_t rep[KB_NKRO_LEN]) { memcpy(rep, nq_last, KB_NKRO_LEN); }

int kb_core_pop_consumer(uint16_t *usage)
{
    if (!cq_n) return 0;
    *usage = cq[cq_head];
    cq_head = (cq_head + 1) % KQ_LEN;
    cq_n--;
    return 1;
}

static int is_vendor(uint16_t code) { return (code >= 0x7F00 && code <= 0x7F0D) || rgb_is_key(code); }

static uint8_t pq[16], pq_head, pq_n;      /* key presses for the lighting; the oldest dropped when full */

int kb_core_pop_press(int *idx)
{
    if (!pq_n) return 0;
    *idx = pq[pq_head];
    pq_head = (uint8_t)((pq_head + 1) % sizeof pq);
    pq_n--;
    return 1;
}

int kb_core_pop_vendor(uint16_t *code)
{
    if (!vq_n) return 0;
    *code = vq[vq_head];
    vq_head = (vq_head + 1) % 8;
    vq_n--;
    return 1;
}

void kb_core_flush(void)
{
    kq_n = 0;
    nq_n = 0;
    cq_n = 0;
}

/* ---------------------------------------------------------------- report building */
/* Mac mode: left / right Alt and GUI change places (bits 2 <-> 3, 6 <-> 7), so the key next to Space is Cmd.
 * Windows mode with the Win key lock on: no GUI at all (bits 3 and 7), whichever key asks for it. Mac mode
 * ignores the lock: Cmd is needed there. */
static uint8_t os_mods(uint8_t m)
{
    if (!set) return m;
    if (!(set->kb_flags & KB_FLAG_MAC)) return (set->kb_flags & KB_FLAG_WINLOCK) ? (uint8_t)(m & ~0x88u) : m;
    return (uint8_t)((m & 0x33u) | (m & 0x44u) << 1 | (m & 0x88u) >> 1);
}

static void build_keyboard(uint8_t rep[8], uint16_t extra)
{
    uint32_t after = 0;
    int n = 0;
    memset(rep, 0, 8);
    if (is_mod(extra)) rep[0] |= (uint8_t)(1u << (extra - 0xE0));
    if (is_key(extra)) rep[2 + n++] = (uint8_t)extra;
    for (int i = 0; i < KB_KEYS; i++) {
        if (is_mod(active[i])) rep[0] |= (uint8_t)(1u << (active[i] - 0xE0));
    }
    while (n < 6) {                        /* the oldest held keys first, no duplicates */
        int best = -1;
        for (int i = 0; i < KB_KEYS; i++) {
            if (is_key(active[i]) && press_seq[i] > after && (best < 0 || press_seq[i] < press_seq[best])) {
                best = i;
            }
        }
        if (best < 0) break;
        after = press_seq[best];
        if (!memchr(&rep[2], (int)active[best], (size_t)n)) rep[2 + n++] = (uint8_t)active[best];
    }
    rep[0] = os_mods(rep[0]);
}

/* NKRO: every held key, no limit and no order (modifiers as in the boot report) */
static void build_nkro(uint8_t rep[KB_NKRO_LEN], uint16_t extra)
{
    memset(rep, 0, KB_NKRO_LEN);
    for (int i = -1; i < KB_KEYS; i++) {
        uint16_t c = i < 0 ? extra : active[i];
        if (is_mod(c)) rep[0] |= (uint8_t)(1u << (c - 0xE0));
        else if (is_key(c)) rep[1 + (c >> 3)] |= (uint8_t)(1u << (c & 7));
    }
    rep[0] = os_mods(rep[0]);
}

static uint16_t build_consumer(void)
{
    int best = -1;
    for (int i = 0; i < KB_KEYS; i++) {
        if (kb_consumer_usage(active[i]) && (best < 0 || press_seq[i] > press_seq[best])) best = i;
    }
    return best < 0 ? 0 : kb_consumer_usage(active[best]);
}

static void update_reports(void)
{
    uint8_t rep[8], nrep[KB_NKRO_LEN];
    build_keyboard(rep, 0);
    kq_push(rep);
    build_nkro(nrep, 0);
    nq_push(nrep);
    cq_push(build_consumer());
}

static uint16_t lookup(int idx)
{
    uint16_t code = set->keymap[kb_core_fn_active() ? 1 : 0][idx];
    return code ? code : set->keymap[0][idx];  /* empty Fn-layer slot falls through to layer 0 */
}

static void key_event(int idx, int down)
{
    if (down) {
        active[idx] = lookup(idx);
        press_seq[idx] = ++seq;
        if (is_key(active[idx])) presses++;
        if (pq_n == sizeof pq) { pq_head = (uint8_t)((pq_head + 1) % sizeof pq); pq_n--; }
        pq[(pq_head + pq_n++) % sizeof pq] = (uint8_t)idx;
        if (is_vendor(active[idx]) && vq_n < 8) {
            vq[(vq_head + vq_n++) % 8] = active[idx];
        }
    } else {
        active[idx] = 0;
    }
    update_reports();
}

/* A momentary key (encoder step): press then release, as two queued reports. */
static void tap(int idx)
{
    uint16_t code = lookup(idx), u = kb_consumer_usage(code);
    uint8_t rep[8], nrep[KB_NKRO_LEN];
    if (is_vendor(code)) {                 /* knob on a keyboard function (Fn+knob: screen brightness) */
        if (vq_n < 8) vq[(vq_head + vq_n++) % 8] = code;
    } else if (u) {
        cq_push(u);
        cq_push(build_consumer());
    } else if (is_key(code) || is_mod(code)) {
        build_keyboard(rep, code);
        kq_push(rep);
        build_keyboard(rep, 0);
        kq_push(rep);
        build_nkro(nrep, code);
        nq_push(nrep);
        build_nkro(nrep, 0);
        nq_push(nrep);
    }
}

/* ---------------------------------------------------------------- public */
void kb_core_init(const kb_settings_t *s)
{
    set = s;
    memset(db_state, 0, sizeof db_state);
    memset(db_count, 0, sizeof db_count);
    memset(db_hold, 0, sizeof db_hold);
    memset(active, 0, sizeof active);
    memset(press_seq, 0, sizeof press_seq);
    seq = 0;
    presses = 0;
    enc_have_prev = 0;
    enc_acc = 0;
    memset(kq_last, 0, sizeof kq_last);
    memset(nq_last, 0, sizeof nq_last);
    cq_last = 0;
    kq_head = kq_n = nq_head = nq_n = cq_head = cq_n = 0;
    vq_head = vq_n = 0;
    pq_head = pq_n = 0;
}

void kb_core_scan(const uint8_t cols[KB_COLS])
{
    for (int c = 0; c < KB_COLS; c++) {
        uint8_t diff = (uint8_t)((cols[c] ^ db_state[c]) & 0x7F);   /* rows 0..6 */
        for (int r = 0; r < 7; r++) {
            int idx = KB_IDX(r, c), down = (db_state[c] >> r) & 1;
            if (db_hold[idx]) {                    /* just pressed: contact bounce, ignore */
                db_hold[idx]--;
                db_count[idx] = 0;
            } else if (!(diff & (1u << r))) {
                db_count[idx] = 0;
            } else if (++db_count[idx] >= (down ? KB_DEBOUNCE_SCANS : KB_PRESS_SCANS)) {
                db_count[idx] = 0;
                db_state[c] ^= (uint8_t)(1u << r);
                if (!down) db_hold[idx] = KB_DEBOUNCE_SCANS;
                key_event(idx, !down);
            }
        }
    }
}

int kb_core_idle(void)
{
    for (int c = 0; c < KB_COLS; c++) {
        if (db_state[c]) return 0;
    }
    return 1;
}

uint32_t kb_core_presses(void)
{
    return presses;
}

int kb_core_key_down(int idx)
{
    if (idx < 0 || idx >= 7 * KB_COLS) return 0;
    return (db_state[idx % KB_COLS] >> (idx / KB_COLS)) & 1;
}

/* Quadrature: 0 -> 1 -> 3 -> 2 -> 0 counts +1 per transition, the reverse -1, skipped states 0.
 * The M87 knob makes one full cycle (4 transitions) per click (measured 2026-11-26: stepping at both
 * 0 and 3, as stock does, sent two presses per click). The state the knob rests in (a detent) is
 * learned from the first sample at boot; a click counts when the knob arrives back there having moved
 * at least 2 transitions one way (so a missed double transition still counts, bounce nets to 0).
 * One click sends knob_presses taps. 3 -> 1 -> 0 ... is stock's R7C0 (Vol-) direction unless knob_reverse. */
void kb_core_encoder(uint8_t state)
{
    static const int8_t qdec[16] = {
        /* prev 0 */ 0, +1, -1, 0,
        /* prev 1 */ -1, 0, 0, +1,
        /* prev 2 */ +1, 0, 0, -1,
        /* prev 3 */ 0, -1, +1, 0,
    };
    state &= 3;
    if (!enc_have_prev) {
        enc_prev = enc_rest = state;
        enc_have_prev = 1;
        return;
    }
    if (state == enc_prev) return;
    enc_acc = (int8_t)(enc_acc + qdec[enc_prev * 4 + state]);
    if (enc_acc > 8) enc_acc = 8;
    if (enc_acc < -8) enc_acc = -8;
    enc_prev = state;
    if (state == enc_rest) {
        int dir = enc_acc >= 2 ? 1 : enc_acc <= -2 ? -1 : 0;
        if (set->knob_reverse) dir = -dir;
        for (int n = 0; dir && n < set->knob_presses; n++) {
            tap(dir > 0 ? KB_IDX_ENC_POS : KB_IDX_ENC_NEG);
        }
        enc_acc = 0;
    }
}

int kb_safe_mode_decide(const uint8_t *samples, int n)
{
    int closed = 0;
    for (int i = 0; i < n; i++) closed += samples[i] ? 1 : 0;
    return n > 0 && closed >= n - 1 && closed >= 2;
}
