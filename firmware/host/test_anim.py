"""Host tests for firmware/src/lcd_anim.c and the flash-writing part of lcd_core.c (installing animations).

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_anim.py
The fake flash models write-enable, 64 KB erase, page program (bits only cleared, never across a page) and the busy
time after both; it counts any erase / program below 0x090000 (must stay 0) and any command other than a status read
while the chip is busy (also 0).
"""
import ctypes
import random
import struct
import sys
import zlib

import test_lcd as T

lib = T.lib
U8P = ctypes.c_char_p
for fn, args, res in [("sim_anim_start", [ctypes.c_int] * 3, None),
                      ("sim_anim_report", [U8P, ctypes.c_uint32, ctypes.c_uint32, U8P], ctypes.c_int),
                      ("sim_anim_poll", [ctypes.c_uint32], None), ("sim_anim_installing", [], ctypes.c_int),
                      ("sim_anim_progress", [ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
                      ("sim_anim_stats", [ctypes.POINTER(ctypes.c_int)], None),
                      ("sim_anim_erase_busy", [ctypes.c_int], None),
                      ("sim_lcd_flash_get", [ctypes.c_uint32, ctypes.c_uint32, U8P], None),
                      ("sim_bus_erase", [ctypes.c_uint32], ctypes.c_int),
                      ("sim_bus_program", [ctypes.c_uint32, U8P, ctypes.c_uint32], ctypes.c_int),
                      ("sim_anim_parse", [U8P, ctypes.c_uint32, ctypes.POINTER(ctypes.c_int)], ctypes.c_int)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

BLOCK, FRAME, BASE = 0x10000, T.FRAME, 0x3B0000
HDR = BASE + FRAME
LOCKED = 0x090000                                   # blocks 0-8: icons, pictures
BOOT = 0x09


def flash(addr, n):
    b = ctypes.create_string_buffer(n)
    lib.sim_lcd_flash_get(addr, n, b)
    return b.raw


def astats():
    s = (ctypes.c_int * 13)()
    lib.sim_anim_stats(s)
    return dict(zip(["n1", "n2", "d1", "d2", "write_bad", "read_busy", "erases", "programs", "busy", "last_erase",
                     "quiet", "boot_n", "boot_d"], s))


class Kb(T.Screen):
    """a screen plus the install commands, as main.c wires them"""
    def __init__(self, img=None, n1=45, n2=24, delay=100, page=0, **kw):
        super().__init__(img, n1=n1, n2=n2, delay=delay, page=page, **kw)
        lib.sim_anim_start(n1, n2, delay)
        lib.sim_anim_erase_busy(30)
        self.tick(400)                                      # reset + init done, first picture up

    def cmd(self, c, payload=b"", length=None):
        p = bytes(payload)
        rep = bytes([5, c, len(p) if length is None else length, 0]) + p
        rep += bytes(64 - len(rep))
        out = ctypes.create_string_buffer(64)
        assert lib.sim_anim_report(rep, 64, self.now, out) == 1, "one reply"
        o = out.raw
        assert o[0] == 5 and o[1] == c
        return o[4:4 + o[2]]

    def send(self, c, payload=b""):
        """a report the keyboard doesn't answer (0x38)"""
        p = bytes(payload)
        rep = bytes([5, c, len(p), 0]) + p
        rep += bytes(64 - len(rep))
        out = ctypes.create_string_buffer(64)
        assert lib.sim_anim_report(rep, 64, self.now, out) == 0, "no reply"

    def until_ok(self, c, payload=b"", limit=2000):
        for _ in range(limit):
            r = self.cmd(c, payload)
            if r[0] != 5:
                return r
            self.tick()
        raise AssertionError(f"0x{c:02X} still busy")

    def install(self, frames1, frames2, d1, d2, verify=True, stream=False, progress=None):
        """what the page does: BEGIN, erase + write each block, check its CRC, END with the header"""
        total = len(frames1) + len(frames2)
        assert self.cmd(0x32, [total] if stream else [])[0] == 0
        for i, fr in enumerate(list(frames1) + list(frames2)):
            blk = 0x3B + i
            assert self.until_ok(0x33, [blk]) == bytes([0, blk])
            while stream and self.cmd(0x35)[1]:                # streamed writes need the erase finished
                pass
            a = blk * BLOCK
            off = 0
            while off < len(fr):
                n = min(56, 256 - ((a + off) & 255), len(fr) - off)
                body = list(((a + off)).to_bytes(3, "little")) + [n] + list(fr[off:off + n])
                if stream:
                    self.send(0x38, body)
                else:
                    assert self.until_ok(0x34, body)[0] == 0
                off += n
            if progress is not None:
                pr = (ctypes.c_int * 2)()
                assert lib.sim_anim_progress(pr) == (1 if stream else 0)
                progress.append(tuple(pr))
            if verify:
                r = self.until_ok(0x36, list(a.to_bytes(3, "little")) + list(len(fr).to_bytes(3, "little")))
                assert r[0] == 0 and struct.unpack_from("<I", r, 1)[0] == zlib.crc32(fr), "frame CRC"
        r = self.until_ok(0x37, [len(frames1), len(frames2)] + list(struct.pack("<HH", d1, d2)) + [1])
        assert r == bytes([0, len(frames1), len(frames2)]), r


def frames(n, seed):
    rnd = random.Random(seed)
    return [rnd.randbytes(FRAME) for _ in range(n)]


# ---------------------------------------------------------------------------- tests
def test_bus_refuses_writes_outside_the_animation_area():
    Kb()
    before = flash(0, LOCKED)
    for a in (0, 0x10000, 0x80000, LOCKED - BLOCK, LOCKED + 0x1000, BASE + 0x1000, 0x800000, 0xFFFFFFFF):
        assert lib.sim_bus_erase(a) == -1, hex(a)
    for a, n in ((LOCKED - 1, 1), (0x8FF00, 256), (0, 4), (BASE + 250, 10), (BASE, 257), (0x7FFFFF, 2), (BASE, 0)):
        assert lib.sim_bus_program(a, b"\0" * max(n, 1), n) == -1, (hex(a), n)
    s = astats()
    assert s["write_bad"] == 0 and s["erases"] == 0 and s["programs"] == 0
    assert flash(0, LOCKED) == before, "icons, pictures and sprites untouched"


def test_install_two_animations_and_play_them():
    f1, f2 = frames(3, 1), frames(2, 2)
    img = T.IMG
    kb = Kb(page=T.ANIM1)
    below = flash(0, BASE)                                 # boot animation and everything below
    kb.wait_frames(2)
    kb.install(f1, f2, 120, 300)
    s = astats()
    assert (s["n1"], s["n2"], s["d1"], s["d2"]) == (3, 2, 120, 300)
    assert s["write_bad"] == 0 and s["read_busy"] == 0 and s["erases"] == 5
    assert flash(0, BASE) == below, "nothing below 0x3B0000 changed"
    assert flash(0x40 * BLOCK, BLOCK) == T.expect_block(img, 0x40) + img[0x40 * BLOCK + FRAME:0x41 * BLOCK], \
        "blocks after the new frames untouched"
    assert not lib.sim_anim_installing()
    # animation 1 plays the new frames at 120 ms, animation 2 at 300 ms; the screen still uses the old n1 / n2 counts
    # in its own copy until lcd_set_stock, which END called
    starts = []
    for k in range(4):
        kb.wait_frames(1)
        starts.append(kb.now)
        assert kb.fb() == f1[k % 3], k
    gaps = [b - a for a, b in zip(starts, starts[1:])]
    assert min(gaps) >= 119 and max(gaps) <= 125, gaps
    kb.page = T.ANIM2
    kb.wait_frames(1)
    starts = []
    for k in range(3):
        kb.wait_frames(1)
        starts.append(kb.now)
        assert kb.fb() in f2
    gaps = [b - a for a, b in zip(starts, starts[1:])]
    assert min(gaps) >= 299 and max(gaps) <= 305, gaps
    kb.clean()
    lib.sim_anim_start(45, 24, 100)                        # power cycle: the header gives the counts again
    s = astats()
    assert (s["n1"], s["n2"], s["d1"], s["d2"]) == (3, 2, 120, 300)



def test_streamed_writes_and_progress():
    f1, f2 = frames(2, 5), frames(1, 6)
    kb = Kb(page=T.ANIM2)
    prog = []
    kb.install(f1, f2, 100, 200, stream=True, progress=prog)
    assert prog == [(1, 3), (2, 3), (3, 3)], prog
    assert kb.cmd(0x35)[1:] == bytes([0, 0, 0]), "idle, not held, no errors"
    assert lib.sim_anim_progress((ctypes.c_int * 2)()) == 0, "no progress after END"
    for k in range(3):
        kb.wait_frames(1)
    assert kb.fb() == f2[0] and astats()["write_bad"] == 0
    # refused streamed writes are counted, not answered
    assert kb.cmd(0x32, [1])[0] == 0
    kb.tick(3)
    kb.send(0x38, list((0x8FFF0).to_bytes(3, "little")) + [8] + [0] * 8)      # in the locked blocks 0-8
    kb.send(0x38, list((BASE + 250).to_bytes(3, "little")) + [10] + [0] * 10)  # across a page
    assert kb.cmd(0x35)[3] == 2
    assert astats()["write_bad"] == 0 and flash(0x8FFF0, 16) == T.IMG[0x8FFF0:LOCKED]
    kb.until_ok(0x37, [0, 0, 100, 0, 100, 0, 0])
    kb.send(0x38, list(BASE.to_bytes(3, "little")) + [4, 0, 0, 0, 0])          # after END: refused quietly
    kb.clean()


def write_frames(kb, frames, first_block, stream=True, busy_screen=False):
    for i, fr in enumerate(frames):
        blk = first_block + i
        assert kb.until_ok(0x33, [blk])[0] == 0
        while kb.cmd(0x35)[1]:                               # as the page: wait for the erase before streaming
            pass
        a, off, k = blk * BLOCK, 0, 0
        while off < len(fr):
            n = min(56, 256 - ((a + off) & 255), len(fr) - off)
            body = list((a + off).to_bytes(3, "little")) + [n] + list(fr[off:off + n])
            kb.send(0x38, body) if stream else kb.until_ok(0x34, body)
            off += n
            k += 1
            if busy_screen and k % 7 == 0:                 # the screen keeps redrawing (banner, clock) meanwhile
                kb.leds ^= 2
                kb.tick(1)
        r = kb.until_ok(0x36, list(a.to_bytes(3, "little")) + list(len(fr).to_bytes(3, "little")))
        assert struct.unpack_from("<I", r, 1)[0] == zlib.crc32(fr), ("frame", i)


def test_streamed_writes_wait_for_a_busy_screen():
    """the 0x1E86ECE9 slowdown: streamed writes were refused while a status page went to the LCD"""
    kb = Kb(page=0)
    lib.sim_anim_erase_busy(6000)                          # a real 64 KB erase outlasts the ~10 ms a write waits
    assert kb.cmd(0x32, [3])[0] == 0
    kb.tick(3)
    write_frames(kb, frames(3, 9), 0x3B, busy_screen=True)
    assert kb.cmd(0x35)[3] == 0, "no refused writes"
    # the 0x1E86ECE9 / 0xDC740C74 host bug: streaming right after ERASE, while the chip still erases
    assert kb.until_ok(0x33, [0x3B])[0] == 0
    kb.send(0x38, list(BASE.to_bytes(3, "little")) + [4, 1, 2, 3, 4])
    assert kb.cmd(0x35)[3] == 1, "refused (counted) while erasing"
    assert kb.stats()["dma_n"] > 0, "the screen really was sending meanwhile"
    kb.until_ok(0x37, [0, 0, 100, 0, 100, 0, 0])
    kb.clean()


def test_boot_animation_install_plays_once_and_persists():
    fb = frames(4, 11)
    kb = Kb(page=0)
    anim_before = flash(BASE, 0x800000 - BASE)
    assert kb.cmd(0x32, [4])[0] == 0
    kb.tick(3)
    write_frames(kb, fb, BOOT)
    starts = []
    r = kb.until_ok(0x37, [4, 0, 150, 0, 0, 0, 3])          # boot header, then it plays once
    assert r == bytes([0, 4, 0]), r
    s = astats()
    assert (s["boot_n"], s["boot_d"], s["write_bad"], s["read_busy"]) == (4, 150, 0, 0)
    kb.until(lambda: kb.fb() == fb[0], 2000)               # (a status page being drawn finishes first)
    starts.append(kb.now)
    for k in range(1, 4):
        kb.wait_frames(1)
        starts.append(kb.now)
        assert kb.fb() == fb[k], k
    gaps = [b - a for a, b in zip(starts, starts[1:])]
    assert min(gaps) >= 149 and max(gaps) <= 155, gaps
    kb.until(lambda: kb.stats()["booting"] == 0, 2000)
    kb.wait_frames(1)
    assert kb.stats()["shown_page"] == 0, "then the page again"
    assert flash(BASE, 0x800000 - BASE) == anim_before, "the animations untouched"
    assert flash(BOOT * BLOCK + FRAME, 16)[:4] == b"M87B"
    info = kb.cmd(0x39)                                     # INFO: no BEGIN needed
    assert info[0] == 0 and info[7] == 4 and struct.unpack_from("<H", info, 8)[0] == 150, info.hex()
    assert (info[1], info[2]) == (45, 24) and struct.unpack_from("<HH", info, 3) == (100, 100)
    lib.sim_anim_start(45, 24, 100)                         # power cycle: the boot header is read again
    assert (astats()["boot_n"], astats()["boot_d"]) == (4, 150)
    # factory (stock's 50 frames at the animations' speed) and bad requests
    assert kb.cmd(0x32)[0] == 0
    assert kb.until_ok(0x37, [51, 0, 100, 0, 0, 0, 3])[0] == 3, "50 boot frames at most"
    assert kb.until_ok(0x37, [4, 0, 5, 0, 0, 0, 3])[0] == 3, "10-2000 ms"
    assert kb.until_ok(0x37, [0xFF, 0, 0, 0, 0, 0, 3]) == bytes([0, 50, 0])
    assert (astats()["boot_n"], astats()["boot_d"]) == (0, 0)
    kb.clean()


def test_boot_header_parse():
    def rec(nb, d, magic=b"M87B"):
        r = magic + bytes([1, nb, 0, 0]) + struct.pack("<HH", d, 0)
        return r + struct.pack("<I", zlib.crc32(r))
    out = (ctypes.c_int * 4)()
    kb = Kb()
    for area, want in [(rec(30, 80), (30, 80)), (rec(30, 80) + rec(51, 80), (30, 80)), (rec(30, 80) + rec(2, 9), (30, 80)),
                       (rec(30, 80) + rec(12, 60), (12, 60)), (rec(30, 80, magic=b"M87A"), (0, 0))]:
        img = bytearray(T.IMG)
        img[BOOT * BLOCK + FRAME:BOOT * BLOCK + FRAME + 736] = area + b"\xff" * (736 - len(area))
        lib.sim_lcd_flash_set(bytes(img), len(img))
        lib.sim_anim_start(45, 24, 100)
        assert (astats()["boot_n"], astats()["boot_d"]) == want, (area.hex(), want)
    lib.sim_lcd_flash_set(T.IMG, len(T.IMG))

def test_screen_reads_nothing_while_installing():
    kb = Kb(page=T.ANIM1)
    kb.wait_frames(1)
    assert kb.cmd(0x32)[0] == 0
    r = kb.cmd(0x33, [0x3B])
    assert r[0] in (0, 5), r
    kb.tick(5)                                             # the hold has taken effect
    lib.sim_anim_erase_busy(500)
    assert kb.until_ok(0x33, [0x3C])[0] == 0
    kb.tick(300)                                           # the screen keeps running (status page 1) during the erase
    s, st = astats(), kb.stats()
    assert s["read_busy"] == 0 and st["shown_page"] == 0, (s, st)
    kb.clean()


def test_busy_and_bad_requests():
    kb = Kb()
    assert kb.cmd(0x33, [0x3B])[0] == 6, "no BEGIN"
    assert kb.cmd(0x34, [0, 0, 0x3B, 4, 1, 2, 3, 4])[0] == 6
    assert kb.cmd(0x37, [1, 1, 100, 0, 100, 0, 1])[0] == 6
    assert kb.cmd(0x32)[0] == 0
    kb.tick(3)
    for blk in (0, 0x08, 0x80, 0xFF):
        assert kb.cmd(0x33, [blk]) == bytes([1, blk])
    for a, n in ((0x8FFF8, 8), (BASE + 250, 10), (0x7FFFF0, 17), (BASE, 57), (BASE, 0)):
        assert kb.cmd(0x34, list(a.to_bytes(3, "little")) + [n] + [0] * min(n, 56))[0] == 1, (hex(a), n)
    assert kb.cmd(0x34, list(BASE.to_bytes(3, "little")) + [8] + [0] * 4, length=8)[0] == 1, "short payload"
    lib.sim_anim_erase_busy(100000)
    assert kb.until_ok(0x33, [0x3B])[0] == 0
    assert kb.cmd(0x34, list(BASE.to_bytes(3, "little")) + [4, 1, 2, 3, 4])[0] == 5, "still erasing"
    assert kb.cmd(0x33, [0x3C])[0] == 5
    assert kb.cmd(0x35)[1:] == bytes([1, 1, 0]), "busy, held, no errors"
    assert kb.cmd(0x37, [70, 0, 100, 0, 100, 0, 1])[0] == 3, "69 frames at most"
    assert kb.cmd(0x37, [1, 1, 5, 0, 100, 0, 1])[0] == 3, "delay 10-2000"
    assert kb.cmd(0x37, [1, 1, 100, 0, 0xD1, 7, 1])[0] == 3
    assert lib.sim_anim_installing(), "still installing after refused ENDs"
    s = astats()
    assert s["write_bad"] == 0 and s["read_busy"] == 0
    kb.clean()


def test_header_records_last_one_counts_and_factory():
    kb = Kb(n1=45, n2=24, delay=100)
    assert kb.cmd(0x32)[0] == 0
    kb.tick(3)
    assert kb.until_ok(0x33, [0x3B])[0] == 0
    for n1, n2, d in [(10, 5, 50), (20, 30, 80)]:
        assert kb.cmd(0x32)[0] == 0
        assert kb.until_ok(0x37, [n1, n2] + list(struct.pack("<HH", d, d + 1)) + [1]) == bytes([0, n1, n2])
        s = astats()
        assert (s["n1"], s["n2"], s["d1"], s["d2"]) == (n1, n2, d, d + 1)
    area = flash(HDR, 736)
    assert area[:4] == b"M87A" and area[16:20] == b"M87A" and area[32:48] == b"\xff" * 16
    assert kb.cmd(0x32)[0] == 0
    assert kb.until_ok(0x37, [0xFF, 0, 0, 0, 0, 0, 1]) == bytes([0, 45, 24]), "factory: stock's counts again"
    assert astats()["d1"] == 100
    lib.sim_anim_start(45, 24, 100)
    assert (astats()["n1"], astats()["n2"]) == (45, 24)
    # fill every place: the next END says "erase block 0x3B first"
    for _ in range(736 // 16 - 3):
        assert kb.cmd(0x32)[0] == 0
        assert kb.until_ok(0x37, [1, 1, 100, 0, 100, 0, 1])[0] == 0
    assert kb.cmd(0x32)[0] == 0
    assert kb.until_ok(0x37, [2, 2, 100, 0, 100, 0, 1])[0] == 8
    assert kb.cmd(0x37, [2, 2, 100, 0, 100, 0, 0])[0] == 0, "without the header: just back to playing"
    assert (astats()["n1"], astats()["n2"]) == (1, 1)
    assert astats()["write_bad"] == 0


def test_parse_ignores_damage_and_factory_blank():
    out = (ctypes.c_int * 4)()
    assert lib.sim_anim_parse(b"\xff" * 736, 736, out) == 0 and list(out) == [1, 2, 3, 4], "factory: unchanged"

    def rec(n1, n2, d1, d2, magic=b"M87A", ver=1):
        r = magic + bytes([ver, n1, n2, 0]) + struct.pack("<HH", d1, d2)
        return r + struct.pack("<I", zlib.crc32(r))
    good = rec(30, 20, 90, 110)
    for bad in (rec(30, 20, 90, 110, magic=b"M87B"), rec(30, 20, 90, 110, ver=2), rec(60, 20, 90, 110),
                rec(30, 20, 9, 110), good[:15] + bytes([good[15] ^ 1])):
        area = good + bad + b"\xff" * (736 - 32)
        assert lib.sim_anim_parse(area, 736, out) == 1 and list(out) == [30, 20, 90, 110], bad.hex()
    area = good + rec(0xFF, 0, 0, 0) + b"\xff" * (736 - 32)
    assert lib.sim_anim_parse(area, 736, out) == 0, "factory record: stock's"


def test_idle_timeout_releases_the_screen():
    kb = Kb(page=T.ANIM1)
    assert kb.cmd(0x32)[0] == 0
    kb.tick(100)
    assert lib.sim_anim_installing()
    lib.sim_anim_poll(kb.now + 14000)
    assert lib.sim_anim_installing()
    lib.sim_anim_poll(kb.now + 15001)
    assert not lib.sim_anim_installing()
    kb.wait_frames(2)
    assert kb.stats()["shown_page"] == T.ANIM1, "playing again"
    kb.clean()


def test_crc_reads_any_range_without_begin():
    kb = Kb()
    r = kb.cmd(0x36, list((0x90000).to_bytes(3, "little")) + list((0x1000).to_bytes(3, "little")))
    assert r[0] == 0 and struct.unpack_from("<I", r, 1)[0] == zlib.crc32(T.IMG[0x90000:0x91000])
    assert kb.cmd(0x36, [0, 0, 0x80, 1, 0, 0])[0] == 1, "past the chip"
    assert kb.cmd(0x36, [0, 0, 0, 1, 0, 1])[0] == 1, "64 KB at most"



def test_screen_alone_never_writes():
    """long mixed run of the screen without any install: no erase, no program, no write enable"""
    name, img = T.IMAGES[-1]
    kb = Kb(img, boot=1, page=0)
    rnd = random.Random(3)
    for _ in range(150):
        kb.tick(rnd.randrange(1, 120))
        if rnd.random() < 0.3:
            kb.page = rnd.choice([0, T.ANIM1, T.ANIM2])
    s = astats()
    assert s["erases"] == 0 and s["programs"] == 0 and s["write_bad"] == 0, (name, s)
    assert kb.stats()["frames"] > 30
    assert flash(0, 0x800000) == img, "the whole chip as it was"
    kb.clean()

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
