"""Host tests for firmware/src/via.c: the VIA app's raw-HID protocol (usevia.app) on top of kb_cfg / kb_core.

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_via.py
"""
import ctypes
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_cfg as C  # noqa: E402  (same DLL: settings, flash model, keyboard core)
import test_kb as T  # noqa: E402

lib = C.lib
for fn, args, res in [("sim_via", [ctypes.c_char_p, ctypes.c_uint32], None),
                      ("sim_via_to_wire", [ctypes.c_int, ctypes.c_int], ctypes.c_int),
                      ("sim_via_from_wire", [ctypes.c_int, ctypes.c_int], ctypes.c_int)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

ROWS, COLS, LAYERS = 8, 15, 2
KM0 = 0                                       # keymap offset in the settings record (layer 0, then layer 1)


def via(*b, now=0):
    rep = bytes(b) + bytes(32 - len(b))
    buf = ctypes.create_string_buffer(rep, 32)
    lib.sim_via(buf, now)
    return buf.raw[:32]


def keymap():
    s = C.live()
    return [list(struct.unpack_from("<120H", s, KM0 + 240 * l)) for l in range(LAYERS)]


def get_key(layer, row, col):
    return struct.unpack(">H", via(0x04, layer, row, col)[4:6])[0]


def set_key(layer, row, col, kc, now=0):
    return via(0x05, layer, row, col, kc >> 8, kc & 255, now=now)


# ---------------------------------------------------------------------------- tests
def test_protocol_basics():
    C.fresh()
    assert via(0x01)[:3] == bytes([0x01, 0x00, 0x0C]), "VIA protocol 12"
    assert via(0x11)[:2] == bytes([0x11, 2]), "2 layers"
    assert via(0x0C)[:2] == bytes([0x0C, 0]) and via(0x0D)[:3] == bytes([0x0D, 0, 0]), "no macros"
    assert via(0x02, 0x01, now=123456)[2:6] == struct.pack(">I", 123456), "uptime"
    assert via(0x02, 0x04)[2:6] == struct.pack(">I", C.info()["proto"]), "firmware version = settings protocol"
    assert via(0x14)[0] == 0xFF and via(0x42)[0] == 0xFF, "unhandled, as QMK"
    assert via(0x07, 0x00, 1, 5)[0] == 0xFF, "only the lighting channel"


def test_bootloader_and_eeprom_reset_do_nothing():
    C.fresh()
    before = C.live()
    e0 = C.stats()["erases"]
    assert via(0x0B)[0] == 0x0B and via(0x0A)[0] == 0x0A
    lib.sim_cfg_poll(60000)
    assert C.live() == before and C.stats()["erases"] == e0, "nothing changed, nothing written"


def test_keycode_translation():
    pairs = [(0x04, 0, 0x04), (0xE0, 0, 0xE0), (0xA8, 0, 0xA8), (0x5F10, 0, 0x5221), (0x5101, 1, 0x5221),
             (0, 0, 0x0000), (0, 1, 0x0001), (0x7F00, 1, 0x7E00), (0x7F0B, 1, 0x7E0B), (0x7F0D, 1, 0x7E0D), (0x7820, 1, 0x7820),
             (0x7C00, 1, 0x7C00)]
    for ours, layer, wire in pairs:
        assert lib.sim_via_to_wire(ours, layer) == wire, (hex(ours), layer)
    for wire, layer, ours in [(0x5221, 0, 0x5F10), (0x0001, 1, 0), (0x0001, 0, 0), (0x0000, 1, 0), (0x7E05, 1, 0x7F05),
                              (0x04, 0, 0x04), (0x7829, 0, 0x7829)]:
        assert lib.sim_via_from_wire(wire, layer) == ours, (hex(wire), layer)
    for wire in (0x5220, 0x5222, 0x4004, 0x7E0E, 0x2004, 0x7C01, 0xA5):   # MO(0), MO(2), LT, beyond ours, mods+key ...
        assert lib.sim_via_from_wire(wire, 0) == -1, hex(wire)


def test_get_and_set_keys_live_then_saved():
    C.fresh()
    km = keymap()
    assert get_key(0, 0, 0) == lib.sim_via_to_wire(km[0][0], 0)
    e0 = C.stats()["erases"]
    r = set_key(0, 2, 1, 0x14, now=1000)               # Q -> KC_Q? row 2 col 1 becomes 0x14
    assert r[4:6] == b"\x00\x14" and keymap()[0][2 * 15 + 1] == 0x14, "live, and the reply shows it"
    assert set_key(1, 1, 1, 0x0001, now=2000)[4:6] == b"\x00\x01" and keymap()[1][16] == 0, "KC_TRNS = use the base key"
    assert set_key(1, 1, 2, 0x7E07, now=3000)[4:6] == b"\x7e\x07" and keymap()[1][17] == 0x7F07, "custom key 7"
    old = keymap()[0][3]
    assert set_key(0, 0, 3, 0x4004, now=4000)[4:6] == struct.pack(">H", lib.sim_via_to_wire(old, 0)), "LT(): refused"
    assert set_key(2, 0, 0, 0x04)[4:6] == b"\0\0" and set_key(0, 8, 0, 0x04)[4:6] == b"\0\0", "out of range"
    lib.sim_cfg_poll(3000 + 9000)                        # the last real change was at 3000 (4000 was refused)
    assert C.stats()["erases"] == e0, "not saved during the editing burst"
    lib.sim_cfg_poll(3000 + 10001)
    assert C.stats()["erases"] == e0 + 1, "one save after the quiet time"
    C.boot()
    assert keymap()[0][31] == 0x14 and keymap()[1][17] == 0x7F07, "kept over a power cycle"
    assert C.stats()["violations"] == 0


def test_remapped_key_types_the_new_code():
    C.fresh()
    set_key(0, T.IDX(3, 1) // 15, T.IDX(3, 1) % 15, 0x1D)   # A -> Z
    T.press(T.IDX(3, 1))
    reps = T.drain_keyboard() if hasattr(T, "drain_keyboard") else None
    assert keymap()[0][T.IDX(3, 1)] == 0x1D
    if reps is not None:
        assert any(0x1D in r[2:] for r in reps), reps


def test_keymap_buffer_read_and_write():
    C.fresh()
    km = keymap()
    wire = b""
    for off in range(0, LAYERS * ROWS * COLS * 2, 28):
        n = min(28, LAYERS * ROWS * COLS * 2 - off)
        r = via(0x12, off >> 8, off & 255, n)
        wire += r[4:4 + n]
    want = b"".join(struct.pack(">H", lib.sim_via_to_wire(km[l][i], l)) for l in range(LAYERS) for i in range(120))
    assert wire == want, "the whole keymap, layer by layer, big-endian"
    off = (1 * 120 + 5) * 2                              # layer 1, key 5 and 6
    r = via(0x13, off >> 8, off & 255, 4, 0x00, 0x29, 0x52, 0x21)
    assert r[4:8] == bytes([0x00, 0x29, 0x52, 0x21])
    assert keymap()[1][5] == 0x29 and keymap()[1][6] == 0x5F10
    r = via(0x12, 0x01, 0xE0, 28)                       # past the end: zeros
    assert r[4:32] == bytes(28)


def test_reset_keymap():
    C.fresh()
    defaults = keymap()
    set_key(0, 0, 1, 0x1D, now=10)
    assert keymap() != defaults
    via(0x06, now=20)
    assert keymap() == defaults
    lib.sim_cfg_poll(20 + 10001)


def test_switch_matrix_state_for_the_key_tester():
    C.fresh()
    T.press(T.IDX(2, 3), n=8)                            # held
    r = via(0x02, 0x03)
    rows = [struct.unpack_from(">H", r, 2 + 2 * row)[0] for row in range(ROWS)]
    assert rows[2] == 1 << 3 and sum(rows) == 1 << 3, rows


def test_lighting_channel():
    C.fresh()
    s = C.live()
    rgb = 487
    assert via(0x08, 3, 1)[3] == s[rgb + 5], "brightness"
    assert via(0x08, 3, 2)[3] == s[rgb + 2], "effect"
    via(0x07, 3, 1, 77, now=5)
    via(0x07, 3, 2, 3, now=6)
    via(0x07, 3, 3, 4, now=7)
    via(0x07, 3, 4, 170, 200, now=8)
    s = C.live()
    assert (s[rgb + 5], s[rgb + 2], s[rgb + 6], s[rgb + 3], s[rgb + 4]) == (77, 3, 4, 170, 200)
    assert s[rgb + 1] & 1, "lights on"
    via(0x07, 3, 2, 9, now=9)
    via(0x07, 3, 3, 5, now=9)
    assert C.live()[rgb + 2] == 3 and C.live()[rgb + 6] == 4, "out of range ignored"
    assert via(0x09, 3)[0] == 0x09 and via(0x08, 3, 9)[0] == 0xFF


if __name__ == "__main__":
    tests = [(n, f) for n, f in globals().items() if n.startswith("test_") and callable(f)]
    failed = 0
    for name, f in tests:
        try:
            f()
            print("ok  ", name)
        except AssertionError as e:
            failed += 1
            import traceback
            print("FAIL", name, e)
            traceback.print_exc(limit=2)
    print(f"{len(tests) - failed}/{len(tests)} passed")
    sys.exit(1 if failed else 0)
