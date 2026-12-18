"""Host tests for firmware/src/kb_core.c + kb_scan.c + keymap.c, through a simulated M87 matrix (kb_sim.c).

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_kb.py
Every test also checks the simulator's error counters: no forbidden pin reached the GPIO layer, no row
driven high against a low column through a pressed key, no floating reads, rows read only after settling.
"""
import ctypes
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
lib = ctypes.CDLL(os.path.join(HERE, "kb_sim.dll" if os.name == "nt" else "kb_sim.so"))
u8p = ctypes.POINTER(ctypes.c_uint8)
for fn, args, res in [("sim_reset", [], None), ("sim_kb_init", [], None),
                      ("sim_set_key", [ctypes.c_int, ctypes.c_int], None), ("sim_set_encoder", [ctypes.c_int], None),
                      ("sim_scan_raw", [ctypes.c_char_p], None), ("sim_scan", [], None),
                      ("sim_poll_encoder", [], None), ("sim_read_encoder", [], ctypes.c_int),
                      ("sim_esc_held", [ctypes.c_int], ctypes.c_int),
                      ("sim_pop_keyboard", [ctypes.c_char_p], ctypes.c_int), ("sim_pop_consumer", [], ctypes.c_int),
                      ("sim_pop_nkro", [ctypes.c_char_p], ctypes.c_int), ("sim_accesses", [], ctypes.c_int),
                      ("sim_current", [ctypes.c_char_p, ctypes.c_char_p], None),
                      ("sim_flush", [], None), ("sim_key_down", [ctypes.c_int], ctypes.c_int),
                      ("sim_fn_active", [], ctypes.c_int), ("sim_consumer_usage", [ctypes.c_int], ctypes.c_int),
                      ("sim_safe_mode_decide", [ctypes.c_char_p, ctypes.c_int], ctypes.c_int),
                      ("sim_pin_allowed", [ctypes.c_int], ctypes.c_int),
                      ("sim_keymap", [ctypes.c_int, ctypes.c_int], ctypes.c_int),
                      ("sim_col_code", [ctypes.c_int], ctypes.c_int),
                      ("sim_errors", [ctypes.POINTER(ctypes.c_int)], None), ("sim_touched", [ctypes.c_char_p], None),
                      ("sim_set_kb_flags", [ctypes.c_int], None)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

COLS = 15
IDX = lambda r, c: r * COLS + c  # noqa: E731
ESC, FN, PC4, ENC_NEG, ENC_POS, KNOB = IDX(0, 0), IDX(5, 10), IDX(6, 14), IDX(7, 0), IDX(7, 1), IDX(0, 14)
KEYMAP = json.load(open(os.path.join(ROOT, "re", "keymap.json")))
QMK_MEDIA = {0xA8: 0xE2, 0xA9: 0xE9, 0xAA: 0xEA, 0xAB: 0xB5, 0xAC: 0xB6, 0xAD: 0xB7, 0xAE: 0xCD, 0xAF: 0x183,
             0xB0: 0xB8, 0xB1: 0x18A, 0xB2: 0x192, 0xB3: 0x194, 0xB4: 0x221, 0xB5: 0x223}
ALLOWED = {0: 0x01, 1: 0x3F, 2: 0x90, 3: 0xFC, 4: 0xF1}     # PA0; PB0-5; PC4, PC7; PD2-7; PE0, PE4-7
EMPTY = bytes(8)
_viol_base = [0]


def errors():
    e = (ctypes.c_int * 6)()
    lib.sim_errors(e)
    return {"forbidden": e[0], "contention": e[1], "floating": e[2], "settle": e[3],
            "guard": e[4] - _viol_base[0]}


def fresh():
    lib.sim_reset()
    lib.sim_flash_wipe()
    e = (ctypes.c_int * 6)()
    lib.sim_errors(e)
    _viol_base[0] = e[4]                       # kb_scan's counter is cumulative across tests
    lib.sim_kb_init()


def scans(n):
    for _ in range(n):
        lib.sim_scan()


def kb_reports():
    out, buf = [], ctypes.create_string_buffer(8)
    while lib.sim_pop_keyboard(buf):
        out.append(buf.raw)
    return out


def nkro_reports():
    out, buf = [], ctypes.create_string_buffer(22)
    while lib.sim_pop_nkro(buf):
        out.append(buf.raw)
    return out


def nrep(mods=0, *codes):
    b = bytearray(22)
    b[0] = mods
    for c in codes:
        b[1 + (c >> 3)] |= 1 << (c & 7)
    return bytes(b)


def current():
    a, b = ctypes.create_string_buffer(8), ctypes.create_string_buffer(22)
    lib.sim_current(a, b)
    return a.raw, b.raw


def cons_reports():
    out = []
    while (u := lib.sim_pop_consumer()) >= 0:
        out.append(u)
    return out


def press(*idxs, n=6):                                  # sent on scan 1, then 5 scans of bounce hold-off
    for i in idxs:
        lib.sim_set_key(i, 1)
    scans(n)


def release(*idxs, n=5):
    for i in idxs:
        lib.sim_set_key(i, 0)
    scans(n)


def rep(mods=0, *keys):
    return bytes([mods, 0] + list(keys) + [0] * (6 - len(keys)))


def raw_scan():
    buf = ctypes.create_string_buffer(COLS)
    lib.sim_scan_raw(buf)
    return list(buf.raw)


def enc_walk(states):
    for s in states:
        lib.sim_set_encoder(s)
        lib.sim_poll_encoder()


# ---------------------------------------------------------------------------- tests
def test_keymap_generated_up_to_date():
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "gen_keymap.py"), "--check"])
    assert r.returncode == 0, "src/keymap.c is stale: run firmware/host/gen_keymap.py"
    sys.path.insert(0, HERE)
    import gen_keymap
    l0, l1 = gen_keymap.layers()
    for i in range(8 * COLS):
        assert lib.sim_keymap(0, i) == l0[i] == KEYMAP["layer0"][i // COLS][i % COLS]
        assert lib.sim_keymap(1, i) == l1[i]
        if i not in gen_keymap.STOCK_FN:
            assert l1[i] == KEYMAP["layer1"][i // COLS][i % COLS]


def test_decoder_codes_match_re():
    for c in range(8, COLS):
        assert KEYMAP["cols"][c] == f"dec{lib.sim_col_code(c)}", c


def test_allow_list():
    for port, ok in ALLOWED.items():
        for bit in range(8):
            assert lib.sim_pin_allowed(port << 8 | 1 << bit) == bool(ok >> bit & 1), (port, bit)
    for bad in [0x000, 0x100, 0x1C1, 0x201, 0x0FF, 0x500, 0x501, 0x700]:   # no bits, mixed, PC0, all PA, PF+
        assert not lib.sim_pin_allowed(bad), hex(bad)
    for good in [0x13F, 0x3FC, 0x4F1, 0x290]:
        assert lib.sim_pin_allowed(good), hex(good)


def test_every_key_scans_to_its_own_bit():
    fresh()
    assert raw_scan() == [0] * COLS
    for r in range(6):
        for c in range(COLS):
            lib.sim_set_key(IDX(r, c), 1)
            got = raw_scan()
            want = [0] * COLS
            want[c] = 1 << r
            assert got == want, (r, c, got)
            lib.sim_set_key(IDX(r, c), 0)
    assert errors() == dict.fromkeys(errors(), 0), errors()


def test_every_key_sends_its_code():
    fresh()
    for r in range(6):
        for c in range(COLS):
            i, code = IDX(r, c), KEYMAP["layer0"][r][c]
            press(i)
            kr, cr = kb_reports(), cons_reports()
            if code in QMK_MEDIA:
                assert cr == [QMK_MEDIA[code]] and kr == [], (r, c, cr, kr)
            elif 0xE0 <= code <= 0xE7:
                assert kr == [rep(1 << (code - 0xE0))] and cr == [], (r, c, kr)
            elif 0x04 <= code <= 0xA4:
                assert kr == [rep(0, code)] and cr == [], (r, c, kr)
            else:                                       # empty slot, Fn
                assert kr == [] and cr == [], (r, c, hex(code), kr, cr)
            assert lib.sim_key_down(i) == 1
            release(i)
            kr, cr = kb_reports(), cons_reports()
            if code in QMK_MEDIA:
                assert cr == [0] and kr == []
            elif 0x04 <= code <= 0xE7 and not (0xA5 <= code <= 0xDF):
                assert kr == [EMPTY] and cr == []
            else:
                assert kr == [] and cr == []
            assert lib.sim_key_down(i) == 0
    assert errors() == dict.fromkeys(errors(), 0), errors()


def test_pc4_has_no_code():
    fresh()
    lib.sim_set_key(PC4, 1)
    got = raw_scan()
    assert got == [0] * 14 + [0x40], got
    scans(10)
    assert lib.sim_key_down(PC4) == 1
    assert kb_reports() == [] and cons_reports() == []
    release(PC4)
    assert kb_reports() == [] and cons_reports() == []


def test_debounce_and_chatter():
    """v0.6.2: a press is sent on the first closed scan; the next 5 scans of that key are ignored (bounce); a
    release needs 5 open scans in a row."""
    fresh()
    a = IDX(3, 1)                                       # A
    lib.sim_set_key(a, 1); scans(1)
    assert kb_reports() == [rep(0, 0x04)] and lib.sim_key_down(a)    # 1 scan = ~1 ms
    for _ in range(20):                                 # bouncing / chattering contact: never 5 open scans in a row
        lib.sim_set_key(a, 0); scans(2)
        lib.sim_set_key(a, 1); scans(2)
    assert kb_reports() == []
    lib.sim_set_key(a, 0); scans(4)
    lib.sim_set_key(a, 1); scans(1)                     # 4 open scans then closed again: still held
    lib.sim_set_key(a, 0); scans(4)
    assert kb_reports() == [] and lib.sim_key_down(a)
    scans(1)
    assert kb_reports() == [EMPTY]


def test_press_bounce_gives_one_press():
    fresh()
    a = IDX(3, 1)
    for s in [1, 0, 1, 0, 0, 1]:                        # typical make bounce in the first 5 ms after the first contact
        lib.sim_set_key(a, s); scans(1)
    assert kb_reports() == [rep(0, 0x04)]               # exactly one press, sent on the first scan
    release(a)
    assert kb_reports() == [EMPTY]


def test_short_tap_and_fast_repeat():
    fresh()
    a = IDX(3, 1)
    lib.sim_set_key(a, 1); scans(2)                     # a 2 ms tap
    lib.sim_set_key(a, 0); scans(4)                     # scans 3..6 are the hold-off (released input ignored)
    assert kb_reports() == [rep(0, 0x04)]
    scans(4)                                            # 4 of 5 open scans
    assert kb_reports() == []
    scans(1)
    assert kb_reports() == [EMPTY]                      # released: a press is never lost, a tap never doubles
    lib.sim_set_key(a, 1); scans(1)                     # pressed again right after: sent at once
    assert kb_reports() == [rep(0, 0x04)]


def test_press_latency_every_key():
    """every key: the report is queued by the first scan that sees it closed"""
    fresh()
    for i in range(6 * COLS):
        code = KEYMAP["layer0"][i // COLS][i % COLS]
        if not (0x04 <= code <= 0xA4):
            continue
        lib.sim_set_key(i, 1); scans(1)
        assert lib.sim_key_down(i), i
        assert nkro_reports()[-1] == nrep(0, code), i
        scans(5)                                        # the hold-off, then a normal release
        release(i)
        nkro_reports(); kb_reports()


def test_modifiers_and_6kro():
    fresh()
    shift = IDX(4, 0)
    letters = [IDX(3, c) for c in range(1, 9)]          # A S D F G H J K
    codes = [KEYMAP["layer0"][3][c] for c in range(1, 9)]
    press(shift)
    assert kb_reports() == [rep(0x02)]
    for i in letters:
        press(i)
    kr = kb_reports()
    assert kr[-1] == rep(0x02, *codes[:6]), kr[-1]
    assert len(kr) == 6                                 # 7th and 8th change nothing
    release(letters[1])                                 # S up -> J (7th pressed) fills in
    assert kb_reports() == [rep(0x02, codes[0], *codes[2:7])]
    release(*letters)
    release(shift)
    assert kb_reports()[-1] == EMPTY


def test_mac_mode_swaps_alt_and_gui():
    fresh()
    l0 = KEYMAP["layer0"]
    where = {c: IDX(r, k) for r, row in enumerate(l0) for k, c in enumerate(row)}
    lalt, lgui, ralt = where[0xE2], where[0xE3], where.get(0xE6)
    press(lalt)
    assert kb_reports() == [rep(0x04)]                  # Windows: LAlt is LAlt
    release(lalt)
    kb_reports()
    lib.sim_set_kb_flags(0x02)                          # Mac mode
    press(lalt)
    assert kb_reports() == [rep(0x08)]                  # ... now LGui (Cmd)
    press(lgui)
    assert kb_reports() == [rep(0x0C)]                  # both held: both bits, swapped
    release(lalt)
    assert kb_reports() == [rep(0x04)]                  # LGui alone -> LAlt (Option)
    release(lgui)
    if ralt is not None:
        press(ralt)
        assert kb_reports()[-1] == rep(0x80)            # RAlt -> RGui
        release(ralt)
    kb_reports()
    lib.sim_set_kb_flags(0x00)
    press(lalt)
    assert kb_reports() == [rep(0x04)]
    release(lalt)


def test_win_lock_blocks_gui_in_windows_mode_only():
    fresh()
    l0 = KEYMAP["layer0"]
    where = {c: IDX(r, k) for r, row in enumerate(l0) for k, c in enumerate(row)}
    lalt, lgui, a = where[0xE2], where[0xE3], where[0x04]
    lib.sim_set_kb_flags(0x04)                          # Windows mode, Win key locked
    press(lgui)
    assert kb_reports() == []                           # no GUI bit at all: nothing changes, nothing sent
    press(a)
    assert kb_reports()[-1] == rep(0x00, 0x04)          # other keys still go out (no Win+A)
    release(a); release(lgui)
    press(lalt)
    assert kb_reports()[-1] == rep(0x04)                # Alt untouched
    release(lalt)
    kb_reports()
    lib.sim_set_kb_flags(0x06)                          # Mac mode ignores the lock: Cmd is needed there
    press(lalt)
    assert kb_reports() == [rep(0x08)]                  # LAlt -> Cmd, as plain Mac mode
    release(lalt)
    press(lgui)
    assert kb_reports()[-1] == rep(0x04)                # LGui -> Option
    release(lgui)
    kb_reports()
    lib.sim_set_kb_flags(0x00)
    press(lgui)
    assert kb_reports() == [rep(0x08)]                  # unlocked: LGui again
    release(lgui)


def test_nkro_reports_every_held_key():
    """The NKRO report carries all held keys at once, the boot report the oldest six; both come from the same
    key events, so with up to six keys they say the same thing."""
    fresh()
    shift = IDX(4, 0)
    letters = [IDX(3, c) for c in range(1, 9)]          # A S D F G H J K
    codes = [KEYMAP["layer0"][3][c] for c in range(1, 9)]
    press(shift)
    assert nkro_reports() == [nrep(0x02)]
    for i in letters:
        press(i)
    nr = nkro_reports()
    assert len(nr) == 8 and nr[-1] == nrep(0x02, *codes), nr[-1].hex()   # 7th and 8th DO change it
    assert kb_reports()[-1] == rep(0x02, *codes[:6])
    release(letters[1])
    assert nkro_reports() == [nrep(0x02, codes[0], *codes[2:])]
    release(*letters)
    release(shift)
    assert nkro_reports()[-1] == nrep(0)
    assert current() == (EMPTY, nrep(0))


def test_nkro_whole_board():
    """Hold every key of the base layer: the final NKRO report has each normal key's bit and the modifiers."""
    fresh()
    held = []
    for i in range(7 * COLS):
        code = KEYMAP["layer0"][i // COLS][i % COLS] if i < 6 * COLS else 0
        if 0x04 <= code <= 0xA4 or 0xE0 <= code <= 0xE7:
            held.append((i, code))
    for i, _ in held:
        lib.sim_set_key(i, 1)
    scans(6)                                            # pressed on scan 1, then the 5-scan hold-off
    normal = [c for _, c in held if c <= 0xA4]
    mods = sum(1 << (c - 0xE0) for _, c in held if c >= 0xE0)
    assert len(normal) > 60, len(normal)
    assert nkro_reports()[-1] == nrep(mods, *normal)
    assert current()[1] == nrep(mods, *normal)
    for i, _ in held:
        lib.sim_set_key(i, 0)
    scans(5)
    assert nkro_reports()[-1] == nrep(0) and kb_reports()[-1] == EMPTY
    lib.sim_flush()
    assert nkro_reports() == [] and kb_reports() == []


def test_fn_layer():
    fresh()
    f1, f6 = IDX(0, 1), IDX(0, 6)
    press(FN)
    assert lib.sim_fn_active() and kb_reports() == [] and cons_reports() == []
    press(f1)                                           # layer1 R0C1 = 0xB3 (my computer)
    assert cons_reports() == [QMK_MEDIA[KEYMAP["layer1"][0][1]]]
    release(FN)                                         # Fn up while F1 still down: F1 keeps its Fn code
    assert not lib.sim_fn_active()
    assert kb_reports() == [] and cons_reports() == []
    release(f1)
    assert cons_reports() == [0] and kb_reports() == []
    press(f6)                                           # without Fn: plain F6
    assert kb_reports() == [rep(0, 0x3F)]
    press(FN)                                           # Fn after the key: F6 stays F6
    release(f6)
    assert kb_reports() == [EMPTY]
    release(FN)
    # Fn + arrows/letters that layer 1 remaps (R3C6..9 -> Home End PgUp ... per keymap.json)
    press(FN)
    for c in range(6, 10):
        press(IDX(3, c))
        assert kb_reports() == [rep(0, KEYMAP["layer1"][3][c])], c
        release(IDX(3, c))
        assert kb_reports() == [EMPTY]
    release(FN)
    assert errors() == dict.fromkeys(errors(), 0), errors()


def test_media_newest_wins():
    fresh()
    press(FN)
    vol_down, vol_up = IDX(0, 11), IDX(0, 12)
    press(vol_down)
    press(vol_up)
    assert cons_reports() == [0xEA, 0xE9]
    release(vol_up)
    assert cons_reports() == [0xEA]
    release(vol_down)
    assert cons_reports() == [0]
    release(FN)
    press(KNOB)                                         # knob press = R0C14 = mute
    assert cons_reports() == [0xE2]
    release(KNOB)
    assert cons_reports() == [0]


def test_consumer_table():
    for code in range(0x10000):
        if code in (0, 0xFFFF) or 0x90 <= code <= 0xC0:
            assert lib.sim_consumer_usage(code) == QMK_MEDIA.get(code, 0), hex(code)


UP = [1, 3, 2, 0]          # one click from rest 0: a full quadrature cycle (measured on the M87, 2026-11-26)
DOWN = [2, 3, 1, 0]


def test_encoder():
    fresh()
    enc_walk([0])                                       # first sample: the knob rests at a detent (state 0)
    enc_walk(UP)                                        # 0 -> 1 -> 3 -> 2 -> 0: one click = R7C1 = Vol+, once
    assert cons_reports() == [0xE9, 0]
    enc_walk(DOWN)                                      # the other way (stock's R7C0 / Vol- direction)
    assert cons_reports() == [0xEA, 0]
    enc_walk([1, 3])                                    # half a click: halfway is not a detent, nothing yet
    assert cons_reports() == []
    enc_walk([1, 0])                                    # ... and back: nothing
    assert cons_reports() == []
    enc_walk(DOWN + DOWN)
    assert cons_reports() == [0xEA, 0, 0xEA, 0]
    enc_walk([1, 0, 1, 0, 1, 0, 2, 0, 2, 0])            # contact bounce at the detent: nothing
    assert cons_reports() == []
    enc_walk([1, 3, 1, 3, 2, 3, 2, 0])                  # bounce in the middle of a click: one step
    assert cons_reports() == [0xE9, 0]
    enc_walk([1, 3, 0])                                 # 3 -> 0 skips a state (+2 counted): still one step
    assert cons_reports() == [0xE9, 0]
    enc_walk([0, 0, 0])                                 # no change
    assert cons_reports() == []
    # through the pins as main.c samples them: state bits = pin low
    for pins_low, want in [(0, 0), (1, 1), (2, 2), (3, 3)]:
        lib.sim_set_encoder(pins_low)
        assert lib.sim_read_encoder() == want
    assert errors() == dict.fromkeys(errors(), 0), errors()


def test_encoder_rest_state_learned():
    fresh()                                             # a knob that rests at state 3 instead
    enc_walk([3, 2, 0, 1, 3])                           # 3 -> 2 -> 0 -> 1 -> 3 = +4
    assert cons_reports() == [0xE9, 0]
    enc_walk([1, 0, 2, 3])
    assert cons_reports() == [0xEA, 0]


def test_encoder_with_fn_held():
    fresh()                                             # layer1 R7C0/1: screen dimmer / brighter (0x7F0D / 0x7F0C)
    lib.sim_pop_vendor.restype = ctypes.c_int
    while lib.sim_pop_vendor() != -1:
        pass
    press(FN)
    enc_walk([0] + UP)
    assert cons_reports() == []                         # no volume while Fn is held
    assert lib.sim_pop_vendor() == 0x7F0C
    enc_walk([0] + DOWN)
    assert lib.sim_pop_vendor() == 0x7F0D
    release(FN)


def test_encoder_during_matrix_scan():
    fresh()
    seq = [0] + UP + DOWN                               # Vol+ then Vol-, sampled once per 1 ms tick
    for s in seq:
        lib.sim_set_encoder(s)
        scans(1)
    assert cons_reports() == [0xE9, 0, 0xEA, 0]


def test_queue_overflow_keeps_final_state():
    fresh()
    keys = [IDX(r, c) for r in (1, 2, 3) for c in range(1, 13)]   # 36 keys: 6 + 36 report changes > 32
    for i in keys:
        press(i)
    for i in keys:
        release(i)
    kr = kb_reports()
    assert len(kr) == 32 and kr[-1] == EMPTY, (len(kr), kr[-1])
    assert all(r != EMPTY for r in kr[:-1])
    press(keys[0])
    lib.sim_flush()
    assert kb_reports() == []
    release(keys[0])
    assert kb_reports() == [EMPTY]


def test_safe_mode_decide():
    d = lambda s: lib.sim_safe_mode_decide(bytes(s), len(s))  # noqa: E731
    assert d([1, 1, 1, 1, 1]) and d([1, 0, 1, 1, 1]) and d([1, 1, 1, 1, 0])
    assert not d([1, 0, 1, 0, 1]) and not d([0, 0, 0, 0, 0]) and not d([0, 1, 1, 1, 0])
    assert not d([]) and not d([1]) and d([1, 1]) and not d([1, 0])


def test_esc_check_through_pins():
    for held, others, want in [(0, [], 0), (1, [], 1), (0, [IDX(0, 1), IDX(1, 0), FN], 0), (1, [FN, IDX(3, 1)], 1)]:
        lib.sim_reset()
        e = (ctypes.c_int * 6)()
        lib.sim_errors(e)
        _viol_base[0] = e[4]
        lib.sim_set_key(ESC, held)
        for o in others:
            lib.sim_set_key(o, 1)
        assert lib.sim_esc_held(5) == want, (held, others)
        assert errors() == dict.fromkeys(errors(), 0), errors()
        t = ctypes.create_string_buffer(5)
        lib.sim_touched(t)
        for p, b in enumerate(t.raw):                  # Esc check: columns + rows only, no encoder/PC4
            assert b & ~ALLOWED[p] == 0
        assert t.raw[2] == 0, "Esc check touched port C"


def test_pins_touched_exactly_the_matrix():
    fresh()
    press(ESC, FN, IDX(3, 3))
    enc_walk([0] + UP)
    release(ESC, FN, IDX(3, 3))
    t = ctypes.create_string_buffer(5)
    lib.sim_touched(t)
    assert list(t.raw) == [ALLOWED[p] for p in range(5)], [hex(b) for b in t.raw]
    assert errors() == dict.fromkeys(errors(), 0), errors()


def test_scan_register_accesses():
    """v0.6.1: one matrix scan = 1 snapshot (10 reads) + 8 setup writes + per column 4 precharge writes, a column
    write, 2 row reads, a write back (+ PC4 on column 14). The old pin-by-pin scan needed ~360."""
    fresh()
    press(IDX(3, 3))
    a = lib.sim_accesses()
    lib.sim_scan_raw(ctypes.create_string_buffer(COLS))
    n = lib.sim_accesses() - a
    assert n == 10 + 8 + 15 * 8 + 1, n
    assert errors() == dict.fromkeys(errors(), 0), errors()


def test_no_contention_with_many_keys():
    fresh()
    every = [IDX(r, c) for r in range(6) for c in range(COLS)]
    press(*every)
    release(*every)
    assert errors() == dict.fromkeys(errors(), 0), errors()


if __name__ == "__main__":
    tests = [(n, f) for n, f in globals().items() if n.startswith("test_") and callable(f)]
    failed = 0
    for name, f in tests:
        try:
            f()
            print("ok  ", name)
        except AssertionError as e:
            failed += 1
            print("FAIL", name, e)
    print(f"{len(tests) - failed}/{len(tests)} passed")
    sys.exit(1 if failed else 0)
