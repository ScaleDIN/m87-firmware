"""Host tests for firmware/src/font_pack.c: the font pack at internal flash 0xB0000 (checking it, installing it).

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_fontpack.py
"""
import ctypes
import struct
import sys
import zlib

import test_lcd as T

lib = T.lib
for fn, args, res in [("sim_font_report", [ctypes.c_char_p, ctypes.c_uint32, ctypes.c_char_p], ctypes.c_int),
                      ("sim_font_stats", [ctypes.POINTER(ctypes.c_int)], None),
                      ("sim_font_area", [ctypes.c_char_p], None), ("sim_font_redraw_hook", [], None)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

PACK = T.PACK
SIZE = 0x30000


def stats():
    s = (ctypes.c_int * 4)()
    lib.sim_font_stats(s)
    return dict(zip(["violations", "erases", "programs", "ok"], s))


def area():
    b = ctypes.create_string_buffer(SIZE)
    lib.sim_font_area(b)
    return b.raw


def cmd(c, payload=b"", length=None):
    p = bytes(payload)
    rep = bytes([5, c, len(p) if length is None else length, 0]) + p
    rep += bytes(64 - len(rep))
    out = ctypes.create_string_buffer(64)
    assert lib.sim_font_report(rep, 64, out) == 1, "one reply"
    o = out.raw
    assert o[0] == 5 and o[1] == c
    return o[4:4 + o[2]]


def install(data):
    for sec in range((len(data) + 4095) // 4096):
        assert cmd(0x3B, [sec]) == bytes([0, sec])
    off = 0
    while off < len(data):
        n = min(56, 256 - (off & 255), len(data) - off)
        assert cmd(0x3C, list(off.to_bytes(3, "little")) + [n] + list(data[off:off + n]))[0] == 0
        off += n
    return cmd(0x3D)


def text_pixels():
    """the status page (time, date ...) drawn now; returns the frame"""
    sc = T.Screen(page=0)
    sc.wait_frames(1)
    return sc.fb()


def test_pack_matches_this_build():
    hdr = struct.unpack_from("<IHHII", PACK)
    assert hdr[0] == 0x4637384D and hdr[1] == 1 and hdr[3] == len(PACK) - 16 and hdr[4] == zlib.crc32(PACK[16:])
    assert len(PACK) <= SIZE, "fits 0xB0000-0xDFFFF"
    assert lib.sim_font_load(PACK, len(PACK), 1) == 1


def test_no_pack_draws_no_text():
    lib.sim_font_load(PACK, len(PACK), 1)
    with_fonts = text_pixels()
    lib.sim_font_load(None, 0, 1)
    assert stats()["ok"] == 0
    without = text_pixels()
    assert with_fonts != without, "the text is gone"
    assert len(set(without[i:i + 2] for i in range(0, len(without), 2))) < len(set(with_fonts[i:i + 2] for i in range(0, len(with_fonts), 2))), \
        "fewer colours: no anti-aliased glyph edges"
    lib.sim_font_load(PACK, len(PACK), 1)


def test_damaged_or_foreign_pack_is_not_used():
    bad = bytearray(PACK); bad[5000] ^= 0x10
    assert lib.sim_font_load(bytes(bad), len(bad), 1) == 0, "one bit off: CRC"
    other = bytearray(PACK); struct.pack_into("<I", other, 12, 0x12345678)
    assert lib.sim_font_load(bytes(other), len(other), 1) == 0, "another build's pack"
    assert lib.sim_font_load(PACK, len(PACK), 0) == 0, "the memory map shows other flash (wrong bank offset)"
    assert lib.sim_font_load(PACK, len(PACK), 1) == 1


def test_install_over_usb():
    lib.sim_font_load(None, 0, 1)
    sc = T.Screen(page=0)
    lib.sim_font_redraw_hook()
    sc.wait_frames(1)
    blank = sc.fb()
    info = cmd(0x3A)
    assert info[1] == 0 and struct.unpack_from("<II", info, 2) == (len(PACK) - 16, zlib.crc32(PACK[16:]))
    assert struct.unpack_from("<II", info, 10) == (0, 0), "nothing installed"
    assert install(PACK) == bytes([0, 1])
    s = stats()
    assert s["ok"] == 1 and s["violations"] == 0 and s["erases"] == (len(PACK) + 4095) // 4096
    assert area()[:len(PACK)] == PACK
    assert cmd(0x3A)[1] == 1 and struct.unpack_from("<I", cmd(0x3A), 10)[0] == len(PACK) - 16
    sc.wait_frames(1)
    assert sc.fb() != blank, "the screen redrew with text"
    sc.clean()


def test_erase_turns_text_off_at_once_and_ranges():
    lib.sim_font_load(PACK, len(PACK), 1)
    assert stats()["ok"] == 1
    assert cmd(0x3B, [47]) == bytes([0, 47]) and stats()["ok"] == 0, "any erase: fonts off before the flash changes"
    assert cmd(0x3D)[1] == 1, "sector 47 is past the pack (34 sectors): still a good pack"
    assert cmd(0x3B, [0]) == bytes([0, 0]) and stats()["ok"] == 0
    assert cmd(0x3B, [48]) == bytes([1, 48]), "0xB0000-0xDFFFF only"
    for off, n in ((SIZE - 8, 9), (SIZE, 1), (250, 10), (0, 57), (0, 0)):
        assert cmd(0x3C, list(off.to_bytes(3, "little")) + [n] + [0] * min(n, 56))[0] == 1, (off, n)
    assert cmd(0x3C, [0, 0, 0, 8, 1, 2, 3], length=7)[0] == 1, "short payload"
    assert stats()["violations"] == 0, "refused before the flash"
    assert cmd(0x3D)[1] == 0, "the header is erased: no pack"
    lib.sim_font_load(PACK, len(PACK), 1)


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
