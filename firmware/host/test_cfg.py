"""Host tests for firmware/src/kb_cfg.c: settings storage (A/B sectors at 0xE0000) and the USB settings protocol,
plus the settings' effect on kb_core (remapped keys, knob presses/reverse, Fn+Esc reset).

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_cfg.py
The simulated flash is NOR (program only clears bits) and records any erase/program outside the two sectors.
"""
import ctypes
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_kb as T  # noqa: E402  (same DLL and helpers)

lib = T.lib
for fn, args, res in [("sim_flash_wipe", [], None), ("sim_flash_get", [ctypes.c_char_p], None),
                      ("sim_flash_set", [ctypes.c_char_p], None), ("sim_flash_fail", [ctypes.c_int, ctypes.c_int], None),
                      ("sim_flash_stats", [ctypes.POINTER(ctypes.c_int)], None), ("sim_cfg_init", [ctypes.c_int], None),
                      ("sim_cfg_report", [ctypes.c_char_p, ctypes.c_int], ctypes.c_int),
                      ("sim_cfg_pop", [ctypes.c_char_p], ctypes.c_int), ("sim_cfg_poll", [ctypes.c_int], None),
                      ("sim_cfg_source", [], ctypes.c_int), ("sim_cfg_seq", [], ctypes.c_int),
                      ("sim_settings_size", [], ctypes.c_int), ("sim_live", [ctypes.c_char_p], None),
                      ("sim_code_known", [ctypes.c_int], ctypes.c_int)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

SIZE, BASE, SECTOR = 1088, 0xE0000, 0x1000
SCR = 512                                   # screen block (lcd_screen.h)
KNOB_OFF, REV_OFF = 480, 481
IDX = T.IDX


# ---------------------------------------------------------------------------- host side of the protocol
def cmd(c, payload=b""):
    rep = bytes([5, c, len(payload), 0]) + payload
    rep += bytes(64 - len(rep))
    assert lib.sim_cfg_report(rep, 64) == 1
    out = ctypes.create_string_buffer(64)
    assert lib.sim_cfg_pop(out) == 1, "no reply"
    r = out.raw
    assert r[0] == 5 and r[1] == c, r[:4]
    assert lib.sim_cfg_pop(out) == 0, "more than one reply"
    return r[4:4 + r[2]]


def info():
    p = cmd(0x20)
    proto, mode, size, keys, layers, kmax, source = struct.unpack_from("<BBHBBBB", p)
    seq, unsaved = struct.unpack_from("<IB", p, 8)
    return dict(proto=proto, mode=mode, size=size, keys=keys, layers=layers, knob_max=kmax,
                source=source, seq=seq, unsaved=unsaved)


def read_all(which=0):
    data = b""
    for off in range(0, SIZE, 56):
        n = min(56, SIZE - off)
        p = cmd(0x21, struct.pack("<HBB", off, n, which))
        assert p[0] == 0 and struct.unpack_from("<H", p, 1)[0] == off and p[3] == n
        data += p[4:4 + n]
    return data


def write_all(data):
    for off in range(0, SIZE, 56):
        chunk = data[off:off + 56]
        p = cmd(0x22, struct.pack("<HB", off, len(chunk)) + chunk)
        assert p[0] == 0, p


def apply(data, save=True, crc=None):
    write_all(data)
    p = cmd(0x23, struct.pack("<IB", zlib.crc32(data) if crc is None else crc, 1 if save else 0))
    status, seq, bad = struct.unpack_from("<BIH", p)
    return status, seq, bad


def settings(km0=None, km1=None, presses=1, reverse=0):
    d = bytearray(read_all(1))
    for layer, km in ((0, km0), (1, km1)):
        for idx, code in (km or {}).items():
            struct.pack_into("<H", d, (layer * 120 + idx) * 2, code)
    d[KNOB_OFF], d[REV_OFF] = presses, reverse
    return bytes(d)


def flash():
    b = ctypes.create_string_buffer(2 * SECTOR)
    lib.sim_flash_get(b)
    return b.raw


def stats():
    s = (ctypes.c_int * 3)()
    lib.sim_flash_stats(s)
    return {"violations": s[0], "erases": s[1], "programs": s[2]}


def boot(keyboard=1):
    """Power cycle: RAM state gone, flash kept."""
    lib.sim_reset()
    if keyboard:
        lib.sim_kb_init()
    else:
        lib.sim_cfg_init(0)


def fresh():
    lib.sim_reset()
    lib.sim_flash_wipe()
    lib.sim_kb_init()


def live():
    b = ctypes.create_string_buffer(SIZE)
    lib.sim_live(b)
    return b.raw


# ---------------------------------------------------------------------------- tests
def test_blank_flash_gives_defaults():
    fresh()
    assert lib.sim_settings_size() == SIZE
    i = info()
    assert i == dict(proto=20, mode=1, size=1088, keys=120, layers=2, knob_max=8, source=0, seq=0, unsaved=0), i
    d = read_all(0)
    assert d == read_all(1) == live()
    assert d[KNOB_OFF] == 1 and d[REV_OFF] == 0 and d[482:487] == bytes(5) and d[495:504] == bytes(9)
    assert d[504:509] == bytes([0xFF, 0xAB, 0xAA, 0x55, 0x15]) and d[509:512] == bytes(3)   # M87 LED places
    assert d[487:495] == bytes([1, 1, 2, 0, 255, 128, 2, 0])        # RGB defaults (0.12.3): on, rainbow wave
    assert d[SCR] == 1 and d[SCR + 1] == 1                       # screen block v1, one page
    for layer in (0, 1):
        for idx in range(120):
            assert struct.unpack_from("<H", d, (layer * 120 + idx) * 2)[0] == lib.sim_keymap(layer, idx)
            assert lib.sim_code_known(lib.sim_keymap(layer, idx))
    assert stats() == {"violations": 0, "erases": 0, "programs": 0}


def test_save_load_and_ab_alternation():
    fresh()
    s1 = settings(km1={IDX(0, 1): 0x04}, presses=3)
    assert apply(s1) == (0, 1, 0xFFFF)
    assert info()["source"] == 1 and info()["unsaved"] == 0
    f = flash()
    assert f[SECTOR:] == b"\xff" * SECTOR                       # B untouched
    boot()
    assert read_all() == s1 and info()["source"] == 1 and info()["seq"] == 1
    s2 = settings(presses=5, reverse=1)
    before_a = flash()[:SECTOR]
    assert apply(s2)[0:2] == (0, 2)
    assert flash()[:SECTOR] == before_a, "save erased the sector holding the newest record"
    boot()
    assert read_all() == s2 and info()["source"] == 2
    s3 = settings()
    before_b = flash()[SECTOR:]
    assert apply(s3)[0:2] == (0, 3)
    assert flash()[SECTOR:] == before_b
    boot()
    assert read_all() == s3 and info()["source"] == 1 and info()["seq"] == 3
    assert stats()["violations"] == 0


def test_apply_without_save_is_live_only():
    fresh()
    s = settings(presses=2)
    assert apply(s, save=False) == (0, 0, 0xFFFF)
    assert live() == s and info()["unsaved"] == 1 and stats()["erases"] == 0
    boot()
    assert live() == read_all(1)


def test_crc_and_invalid_values_rejected():
    fresh()
    good = live()
    s = settings(presses=4)
    assert apply(s, crc=zlib.crc32(s) ^ 1)[0] == 2
    assert live() == good
    for bad_data, bad_idx in [(settings(km0={IDX(2, 3): 0x1234}), 2 * 15 + 3),
                              (settings(km1={IDX(7, 1): 0xA6}), 120 + 106),
                              (settings(presses=0), 240), (settings(presses=9), 240),
                              (settings(reverse=2), 241),
                              (settings()[:489] + b"\x08" + settings()[490:], 247 + 2)]:   # RGB effect
        st, seq, bad = apply(bad_data)
        assert (st, bad) == (3, bad_idx), (st, bad, bad_idx)
        assert live() == good
    assert stats()["erases"] == 0


def test_range_errors():
    fresh()
    for off, n in [(0, 0), (0, 57), (1076, 13), (1088, 1), (0xFFFF, 1)]:
        assert cmd(0x21, struct.pack("<HBB", off, n, 0))[0] == 1
        assert cmd(0x22, struct.pack("<HB", off, n) + bytes(min(n, 56)))[0] == 1


def test_interrupted_save_keeps_previous():
    fresh()
    s1 = settings(presses=2)
    assert apply(s1)[0] == 0
    for fail_at in (1, 2, 3):                                     # each of the 3 page writes
        lib.sim_flash_fail(fail_at, 0)
        assert apply(settings(presses=7))[0] == 4
        lib.sim_flash_fail(0, 0)
        boot()
        assert read_all() == s1 and info()["seq"] == 1, fail_at
    lib.sim_flash_fail(0, 1)                                      # erase fails
    assert apply(settings(presses=7))[0] == 4
    lib.sim_flash_fail(0, 0)
    boot()
    assert read_all() == s1


def test_first_save_interrupted_gives_defaults():
    fresh()
    lib.sim_flash_fail(2, 0)
    assert apply(settings(presses=6))[0] == 4
    lib.sim_flash_fail(0, 0)
    boot()
    assert info()["source"] == 0 and live() == read_all(1)


def test_corrupted_record_falls_back_to_other_sector():
    fresh()
    s1, s2 = settings(presses=2), settings(presses=3)
    apply(s1)
    apply(s2)                                                     # s2 in B (seq 2), s1 in A (seq 1)
    f = bytearray(flash())
    f[SECTOR + 16 + 100] ^= 0x01                                  # damage B's payload: CRC fails
    lib.sim_flash_set(bytes(f))
    boot()
    assert read_all() == s1 and info()["source"] == 1
    f = bytearray(flash())
    f[0] = 0                                                      # damage A's magic too
    lib.sim_flash_set(bytes(f))
    boot()
    assert info()["source"] == 0 and live() == read_all(1)


def test_seq_wraparound():
    fresh()
    s_old, s_new = settings(presses=2), settings(presses=3)
    f = bytearray(b"\xff" * 2 * SECTOR)

    def rec(seq, data):
        return struct.pack("<IHHII", 0x5338374D, 3, 1088, seq & 0xFFFFFFFF, zlib.crc32(data)) + data
    r = rec(0xFFFFFFFF, s_old)
    f[0:len(r)] = r
    r = rec(0, s_new)
    f[SECTOR:SECTOR + len(r)] = r
    lib.sim_flash_set(bytes(f))
    boot()
    assert read_all() == s_new and info()["source"] == 2


def test_defaults_command():
    fresh()
    apply(settings(presses=4))
    assert cmd(0x24, b"\x00")[0] == 0
    assert live() == read_all(1) and info()["unsaved"] == 1
    boot()
    assert read_all()[KNOB_OFF] == 4                              # not saved
    assert cmd(0x24, b"\x01")[0] == 0
    boot()
    assert live() == read_all(1) and info()["source"] in (1, 2)


def test_remap_takes_effect_immediately():
    fresh()
    a = IDX(3, 1)
    apply(settings(km0={a: 0x05}), save=False)                   # A -> B
    T.press(a)
    assert T.kb_reports() == [T.rep(0, 0x05)]
    T.release(a)
    assert T.kb_reports() == [T.EMPTY]
    T.press(a)                                                    # held while the map changes back:
    apply(settings(), save=False)
    T.release(a)                                                  # releases with the code it pressed with
    assert T.kb_reports() == [T.rep(0, 0x05), T.EMPTY]
    T.press(T.FN, IDX(0, 1))                                      # Fn layer remap: Fn+F1 -> calculator
    apply(settings(km1={IDX(0, 1): 0xB2}), save=False)
    T.release(IDX(0, 1))
    T.press(IDX(0, 1))
    assert T.cons_reports()[-1] == 0x192
    T.release(IDX(0, 1), T.FN)


def test_knob_presses_and_reverse():
    fresh()
    apply(settings(presses=3), save=False)
    T.enc_walk([0] + T.UP)
    assert T.cons_reports() == [0xE9, 0] * 3
    apply(settings(presses=2, reverse=1), save=False)
    T.enc_walk(T.DOWN)                                            # stock's Vol- direction, reversed
    assert T.cons_reports() == [0xE9, 0] * 2
    T.enc_walk(T.UP)
    assert T.cons_reports() == [0xEA, 0] * 2
    apply(settings(presses=8), save=False)                        # the most: all 16 entries kept
    T.enc_walk(T.DOWN)
    assert T.cons_reports() == [0xEA, 0] * 8


def test_knob_remapped_to_keys():
    fresh()                                                       # knob -> Up/Down arrows
    apply(settings(km0={IDX(7, 0): 0x51, IDX(7, 1): 0x52}, presses=2), save=False)
    T.enc_walk([0] + T.UP)
    assert T.kb_reports() == [T.rep(0, 0x52), T.EMPTY] * 2 and T.cons_reports() == []


def test_stock_fn_functions_send_nothing():
    fresh()
    T.press(T.FN)
    for idx in (28, 29, 44, 59, 81, 74, 89, 88, 82, 79, 80, 30):
        T.press(idx)
        T.release(idx)
    T.release(T.FN)
    assert T.kb_reports() == [] and T.cons_reports() == []


def test_fn_esc_hold_resets_to_defaults():
    fresh()
    apply(settings(presses=5))
    erases = stats()["erases"]
    T.press(T.FN)
    T.press(T.ESC)
    for ms in range(0, 3000, 100):
        lib.sim_cfg_poll(1000 + ms)
    assert live()[KNOB_OFF] == 5, "reset before 3 s"
    lib.sim_cfg_poll(4000)
    assert live() == read_all(1) and stats()["erases"] == erases + 1
    for ms in range(4000, 9000, 500):                             # still held: once only
        lib.sim_cfg_poll(ms)
    assert stats()["erases"] == erases + 1
    assert T.kb_reports() == [] and T.cons_reports() == []
    T.release(T.ESC, T.FN)
    boot()
    assert live() == read_all(1) and info()["seq"] == 2
    # Esc alone does nothing; Fn released early does nothing
    T.press(T.ESC)
    lib.sim_cfg_poll(0); lib.sim_cfg_poll(5000)
    assert stats()["erases"] == erases + 1
    T.release(T.ESC)
    assert T.kb_reports() == [T.rep(0, 0x29), T.EMPTY]
    T.press(T.FN)
    T.press(T.ESC)
    lib.sim_cfg_poll(10000)
    T.release(T.ESC)
    lib.sim_cfg_poll(14000)
    assert stats()["erases"] == erases + 1
    T.release(T.FN)


def test_keys_command():
    fresh()
    p = cmd(0x25)
    assert p == bytes(16)
    T.press(T.FN, IDX(3, 1), T.PC4)
    p = cmd(0x25)
    bits = {i for i in range(120) if p[1 + i // 8] >> (i % 8) & 1}
    assert p[0] == 1 and bits == {T.FN, IDX(3, 1), T.PC4}, bits
    T.release(T.FN, IDX(3, 1), T.PC4)


def test_safe_mode():
    fresh()
    s = settings(presses=6)
    apply(s)
    boot(keyboard=0)
    i = info()
    assert i["mode"] == 0 and i["seq"] == 1 and read_all() == s
    assert cmd(0x25) == bytes(16)
    assert cmd(0x24, b"\x01")[0] == 0                             # repair from safe mode
    lib.sim_cfg_poll(0); lib.sim_cfg_poll(10000)                  # no reset key handling
    boot()
    assert live() == read_all(1)


def test_other_commands_not_handled():
    fresh()
    for c in (0x01, 0x02, 0x10, 0x11, 0x1F, 0x26, 0x30):
        rep = bytes([5, c, 0, 0]) + bytes(60)
        assert lib.sim_cfg_report(rep, 64) == 0
    assert lib.sim_cfg_report(bytes([6, 0x20, 0, 0]) + bytes(60), 64) == 0
    assert lib.sim_cfg_report(bytes([5, 0x20]), 2) == 0


def test_settings_page_knows_the_firmware_protocol():
    """the page refuses settings formats it doesn't list ("unknown settings format"): it must list kb_cfg.h's"""
    import re
    h = open(os.path.join(HERE, "..", "src", "kb_cfg.h"), encoding="utf-8").read()
    proto = int(re.search(r"#define KB_CFG_PROTO\s+(\d+)u", h).group(1))
    js = open(os.path.join(HERE, "..", "..", "webui", "ui", "device.js"), encoding="utf-8").read()
    known = re.search(r"if \(!\[([\d, ]+)\]\.includes\(info\.proto\)", js).group(1)
    assert proto in [int(x) for x in known.split(",")], (proto, known)


def test_settings_page_built_from_current_sources():
    import subprocess
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "..", "..", "webui", "build.py"), "--check"])
    assert r.returncode == 0, "webui/m87-settings.html is stale: run python webui/build.py"


def test_no_flash_access_outside_settings():
    assert stats()["violations"] == 0


# ---------------------------------------------------------------------------- v0.5: LCD settings
for fn, args, res in [("sim_pop_vendor", [], ctypes.c_int), ("sim_cfg_set_lcd_page", [ctypes.c_int, ctypes.c_int], None)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res
PAGE_OFF, FLAGS_OFF, DELAY_OFF = 482, 483, 484


def test_lcd_fields_default_zero_and_valid():
    fresh()
    d = live()
    assert d[PAGE_OFF] == 0 and d[FLAGS_OFF] == 0 and d[DELAY_OFF:DELAY_OFF + 2] == bytes(2)
    s = bytearray(settings())
    s[PAGE_OFF], s[FLAGS_OFF] = 5, 1
    struct.pack_into("<H", s, DELAY_OFF, 40)
    assert apply(bytes(s))[0] == 0
    boot()
    d = live()
    assert (d[PAGE_OFF], d[FLAGS_OFF], struct.unpack_from("<H", d, DELAY_OFF)[0]) == (5, 1, 40)
    s[PAGE_OFF] = 6
    assert apply(bytes(s))[0:3:2] == (3, 243)


def test_kb_flags_6kro_switch_valid():
    """byte 486 (v0.6): bit0 = 6KRO only; 0 (also every older record) = NKRO; bit1 (v0.10) = Mac mode;
    bit2 (protocol 20) = Win key lock; other bits rejected (bad 246)."""
    fresh()
    assert live()[486] == 0
    s = bytearray(settings())
    s[486] = 1
    assert apply(bytes(s))[0] == 0
    boot()
    assert live()[486] == 1
    s[486] = 3                                           # 6KRO + Mac mode
    assert apply(bytes(s))[0] == 0
    assert live()[486] == 3
    s[486] = 7                                           # + Win key lock (bit2, protocol 20)
    assert apply(bytes(s))[0] == 0
    assert live()[486] == 7
    s[486] = 8
    st, seq, bad = apply(bytes(s))
    assert (st, bad) == (3, 246)
    assert live()[486] == 7


def v1_record(seq, data512):
    return struct.pack("<IHHII", 0x5338374D, 1, 512, seq, zlib.crc32(data512)) + data512


def test_v1_record_migrates():
    """A v0.4-v0.6 record (version 1, 512 bytes) still loads: the default screen is added, lcd_page 1 / 2 (the
    animations then) become 4 / 5; it stays version 1 in flash until the next save (older firmware keeps it)."""
    for old_page, new_page in [(0, 0), (1, 4), (2, 5)]:
        fresh()
        d = bytearray(read_all(1)[:512])
        d[KNOB_OFF], d[PAGE_OFF], d[486] = 3, old_page, 1
        f = bytearray(b"\xff" * 2 * SECTOR)
        r = v1_record(7, bytes(d))
        f[0:len(r)] = r
        lib.sim_flash_set(bytes(f))
        boot()
        s = live()
        assert info()["source"] == 1 and info()["seq"] == 7
        assert s[KNOB_OFF] == 3 and s[486] == 1 and s[PAGE_OFF] == new_page
        assert s[SCR:] == read_all(1)[SCR:], "default screen added"
        assert flash()[:len(r)] == bytes(r), "loading never writes"
        assert apply(s)[0] == 0                                   # next save: version 2 in the other sector
        assert struct.unpack_from("<HH", flash(), SECTOR + 4) == (3, 1088)
        assert flash()[:len(r)] == bytes(r), "the old record stays for older firmware"


def test_screen_block_checked():
    """bad screen data is refused with bad = 512 + its byte offset (lcd_screen_check)"""
    fresh()
    good = live()
    W0 = SCR + 28                                                 # page 0, widget 0
    cases = [(SCR, 2, SCR), (SCR + 1, 0, SCR + 1), (SCR + 1, 5, SCR + 1),
             (W0, 15, W0), (W0 + 1, 10, W0 + 1),                   # type (14 SIGNAL is v0.12), x + w past the 12 columns
             (W0 + 6, 8, W0 + 6), (W0 + 5, 4, W0 + 5),            # colour slot, LINK option
             (SCR + 28 + 8 * 12, 0, None),                        # an unused page stays valid
             (SCR + 412, ord("a"), SCR + 412), (SCR + 500, 1, SCR + 500)]
    for off, val, bad in cases:
        s = bytearray(good)
        s[off] = val
        st, seq, b = apply(bytes(s))
        if bad is None:
            assert st == 0, (off, st)
            continue
        assert (st, b) == (3, bad), (off, val, st, b, bad)
        assert live() == good
    s = bytearray(good)                                          # a text with a hole after its end
    s[SCR + 412:SCR + 415] = b"A\x00B"
    assert apply(bytes(s))[0:3:2] == (3, SCR + 414)


def test_screen_layout_saved():
    fresh()
    s = bytearray(live())
    s[SCR + 1] = 2                                               # two pages
    s[SCR + 28 + 96:SCR + 28 + 104] = bytes([8, 0, 0, 12, 2, 1, 2, 0])   # page 2: centred text slot 0
    s[SCR + 412:SCR + 420] = b"HELLO M8"
    s[SCR + 4:SCR + 7] = b"\x10\x20\x30"                         # background top colour
    assert apply(bytes(s)) == (0, 1, 0xFFFF)
    boot()
    assert live() == bytes(s)


def test_page_from_keyboard_saved_after_quiet_time():
    fresh()
    e0 = stats()["erases"]
    lib.sim_cfg_set_lcd_page(4, 1000)
    lib.sim_cfg_set_lcd_page(5, 4000)
    assert live()[PAGE_OFF] == 5
    lib.sim_cfg_poll(13999)
    assert stats()["erases"] == e0, "saved before 10 s of quiet"
    lib.sim_cfg_poll(14000)
    assert stats()["erases"] == e0 + 1
    lib.sim_cfg_poll(30000)
    assert stats()["erases"] == e0 + 1, "saved twice"
    boot()
    assert live()[PAGE_OFF] == 5
    lib.sim_cfg_set_lcd_page(5, 0)          # unchanged: no save
    lib.sim_cfg_set_lcd_page(7, 0)          # out of range: ignored
    lib.sim_cfg_poll(20000)
    assert stats()["erases"] == e0 + 1 and live()[PAGE_OFF] == 5


def test_fn_end_home_give_vendor_events():
    fresh()
    end = [i for i in range(105) if lib.sim_keymap(1, i) == 0x7F07]
    home = [i for i in range(105) if lib.sim_keymap(1, i) == 0x7F08]
    assert len(end) == 1 and len(home) == 1
    assert lib.sim_pop_vendor() == -1
    T.press(T.FN)
    T.press(end[0])
    T.release(end[0])
    T.press(home[0])
    T.release(home[0])
    T.release(T.FN)
    assert lib.sim_pop_vendor() == 0x7F07
    assert lib.sim_pop_vendor() == 0x7F08
    assert lib.sim_pop_vendor() == -1
    assert all(r == bytes(8) for r in T.kb_reports()), "vendor keys must not reach the host"
    T.press(end[0])                          # without Fn: the base-layer key, no vendor event
    T.release(end[0])
    assert lib.sim_pop_vendor() == -1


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
