"""Host tests for firmware/src/lcd_core.c: the shared SPI bus (LCD + external flash) and the screen state machine.

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_lcd.py
The fake bus has two chip-selects; the flash model fails the run on any command except 03 / 9F / 90, and the
ST7789 model checks every window and pixel and keeps a 240x135 framebuffer that is compared byte for byte with
what the flash contents should give (animations) or with lcd_status.c run on its own (status pages, v0.7). Runs on a synthetic flash image, and also on backups/external_1.bin when
it is there (not in git).
"""
import ctypes
import os
import random
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
lib = ctypes.CDLL(os.path.join(HERE, "lcd_sim.dll" if os.name == "nt" else "lcd_sim.so"))
U8P = ctypes.c_char_p
for fn, args, res in [("sim_lcd_flash_set", [U8P, ctypes.c_uint32], None),
                      ("sim_lcd_flash_poke", [ctypes.c_uint32, U8P, ctypes.c_uint32], None),
                      ("sim_lcd_reset_model", [], None),
                      ("sim_lcd_init", [ctypes.c_int] * 5 + [ctypes.c_uint32], ctypes.c_int),
                      ("sim_lcd_task", [ctypes.c_uint32, ctypes.c_int, ctypes.c_int, ctypes.c_int], None),
                      ("sim_lcd_fb", [U8P], None), ("sim_lcd_stats", [ctypes.POINTER(ctypes.c_int)], None),
                      ("sim_lcd_active", [], ctypes.c_int), ("sim_lcd_set_rems", [ctypes.c_int], None),
                      ("sim_lcd_timing", [ctypes.POINTER(ctypes.c_uint32)], None),
                      ("sim_lcd_page_step", [ctypes.c_int] * 5, ctypes.c_int),
                      ("sim_lcd_set_screen", [U8P], None),
                      ("sim_lcd_set_status", [ctypes.POINTER(ctypes.c_uint32), U8P], None),
                      ("sim_lcd_stock_config", [U8P, ctypes.c_uint32, ctypes.POINTER(ctypes.c_int)], None),
                      ("sim_lcd_bus_read", [ctypes.c_uint32, U8P, ctypes.c_uint32], ctypes.c_int)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

W, H = 240, 135
FRAME = W * H * 2
BLOCK = 0x10000
SYNC_MAX = 64          # CPU-driven bytes one lcd_task call may move (commands); pixels go by DMA
ANIM1, ANIM2 = 4, 5    # page numbers of the animations (0-3 = status pages)
sys.path.insert(0, HERE)
import preview_status as PS  # noqa: E402  (status_sim.dll: the same renderer, run directly)

NOCLOCK = dict(time_ok=0, hour=0, min=0, sec=0, wday=0, day=1, month=1, year=0, wpm=0, keys=0, hist=bytes(30),
               link=0, link_st=0, blink=0, mac=0, bat=0, rssi=0)          # the sim's model is all zero there


# ---------------------------------------------------------------------------- flash images
def synthetic():
    rnd = random.Random(87)
    img = bytearray(b"\xff" * 0x800000)
    for blk in range(0x09, 0x80):
        img[blk * BLOCK:blk * BLOCK + FRAME] = rnd.randbytes(FRAME)
    return bytes(img)


IMAGES = [("synthetic", synthetic())]
_backup = os.path.join(ROOT, "backups", "external_1.bin")
if os.path.exists(_backup):
    IMAGES.append(("external_1.bin", open(_backup, "rb").read()))
IMG = IMAGES[0][1]
PACK = open(os.path.join(HERE, "..", "src", "lcd_font_pack.bin"), "rb").read()   # the font pack (font_pack.h)
lib.sim_font_load.argtypes = [ctypes.c_char_p, ctypes.c_uint32, ctypes.c_int]
assert lib.sim_font_load(PACK, len(PACK), 1) == 1, "font pack doesn't match lcd_font.c: run gen_font.py"


def expect_status(leds=0, page=0, screen=None, **model):
    """the status page as lcd_status.c draws it on its own (status_sim.dll)"""
    m = dict(NOCLOCK, leds=leds, **model)
    return PS.frame(screen or PS.default_screen(), page, **m)


def expect_block(img, blk):
    return img[blk * BLOCK:blk * BLOCK + FRAME]


# ---------------------------------------------------------------------------- driving the sim
class Screen:
    def __init__(self, img=None, n1=45, n2=24, delay=100, boot=0, page=0, leds=0, sdelay=0, port=1, screen=None):
        # port: 1 = with DMA, 2 = CPU transfers only, 0 = no bus
        lib.sim_lcd_flash_set(img or IMG, len(img or IMG))
        lib.sim_lcd_reset_model()
        lib.sim_lcd_set_rems(0x5E16)
        self.page, self.leds, self.delay = page, leds, sdelay
        if screen:
            lib.sim_lcd_set_screen(bytes(screen))
        self.now = 0
        self.port = port
        self.rc = lib.sim_lcd_init(n1, n2, delay, boot, port, 0)

    def tick(self, n=1):
        for _ in range(n):
            self.now += 1
            lib.sim_lcd_task(self.now, self.page, self.leds, self.delay)

    def stats(self):
        s = (ctypes.c_int * 18)()
        lib.sim_lcd_stats(s)
        keys = ["flash_bad", "lcd_bad", "order_bad", "flash_cmds", "lcd_cmds", "selects", "max_task_bytes",
                "backlight", "frames", "renders", "shown_page", "booting", "madctl", "colmod", "reset", "last_bad",
                "collide", "dma_n"]
        return dict(zip(keys, s))

    def fb(self):
        b = ctypes.create_string_buffer(FRAME)
        lib.sim_lcd_fb(b)
        return b.raw

    def until(self, cond, limit=60000):
        start = self.now
        while not cond():
            assert self.now - start < limit, "timed out"
            self.tick()

    def wait_frames(self, n, limit=60000):
        target = self.stats()["frames"] + n
        self.until(lambda: self.stats()["frames"] >= target, limit)

    def clean(self):
        s = self.stats()
        assert (s["flash_bad"], s["lcd_bad"], s["order_bad"], s["collide"]) == (0, 0, 0, 0), s
        if self.port == 1:
            assert s["max_task_bytes"] <= SYNC_MAX, s["max_task_bytes"]


# ---------------------------------------------------------------------------- tests
def test_stock_config_from_backup_and_defaults():
    out = (ctypes.c_int * 3)()
    lib.sim_lcd_stock_config(None, 0, out)
    assert list(out) == [45, 24, 100]
    sector = bytearray(b"\xff" * 0x1000)
    lib.sim_lcd_stock_config(bytes(sector), len(sector), out)
    assert list(out) == [45, 24, 100]
    rec = bytearray(64)
    rec[0x22], rec[0x2E] = 10, 5
    rec[0x2B:0x2D] = struct.pack("<H", 250)
    sector[0:64] = bytes(64)                     # an older record ...
    sector[64:128] = rec                         # ... the newest one wins
    lib.sim_lcd_stock_config(bytes(sector), len(sector), out)
    assert list(out) == [10, 5, 250]
    rec[0x22] = 65                               # 65 + 5 > 69: implausible -> defaults
    sector[64:128] = rec
    lib.sim_lcd_stock_config(bytes(sector), len(sector), out)
    assert list(out) == [45, 24, 100]
    internal = os.path.join(ROOT, "backups", "internal_1.bin")
    if os.path.exists(internal):
        d = open(internal, "rb").read()[0x83000:0x84000]
        lib.sim_lcd_stock_config(d, len(d), out)
        assert list(out) == [45, 24, 100], list(out)


def test_unknown_flash_leaves_screen_off():
    lib.sim_lcd_flash_set(IMG, len(IMG))
    lib.sim_lcd_reset_model()
    lib.sim_lcd_set_rems(0xEF16)
    assert lib.sim_lcd_init(45, 24, 100, 1, 1, 0) == -1
    assert lib.sim_lcd_active() == 0
    for t in range(1, 500):
        lib.sim_lcd_task(t, 0, 0, 0)
    s = Screen.stats(None)
    assert s["dma_n"] == 0
    assert s["lcd_cmds"] == 0 and s["backlight"] == 0 and s["flash_bad"] == 0
    assert Screen(port=0).rc == -1               # no bus at all


def test_reset_and_init_timing():
    sc = Screen()
    assert sc.rc == 0
    sc.until(lambda: sc.stats()["frames"] >= 1)
    t = (ctypes.c_uint32 * 12)()
    lib.sim_lcd_timing(t)
    log = [(v >> 31, v & 0x7FFFFFFF) for v in t[4:4 + t[3]]]
    assert [lv for lv, _ in log] == [0, 1, 0], log
    assert log[1][1] - log[0][1] >= 20 and log[2][1] - log[1][1] >= 20
    assert t[0] - log[2][1] >= 120, "first command less than 120 ms after reset"
    assert t[2] - t[1] >= 120, "command less than 120 ms after sleep-out"
    s = sc.stats()
    assert s["madctl"] == 0x70 and s["colmod"] == 0x05 and s["reset"] == 0
    sc.clean()


def test_status_page_drawn_by_renderer():
    """the status page is lcd_status.c's picture, pixel for pixel, and needs no flash reads"""
    for name, img in IMAGES:
        for leds in (0, 2, 7):
            sc = Screen(img, leds=leds)
            sc.until(lambda: sc.stats()["frames"] >= 1)
            cmds = sc.stats()["flash_cmds"]
            assert sc.fb() == expect_status(leds), (name, leds)
            assert sc.stats()["shown_page"] == 0 and sc.stats()["renders"] == 1
            sc.tick(300)
            assert sc.stats()["flash_cmds"] == cmds and sc.stats()["renders"] == 1, "idle page redrawn / read flash"
            sc.clean()


def test_status_page_spread_over_calls():
    """a status page: layout in one call, then one row per call: >= 136 calls from change to picture"""
    sc = Screen()
    sc.wait_frames(1)
    t0 = sc.now
    sc.leds = 2
    sc.wait_frames(1)
    assert sc.now - t0 >= 136, sc.now - t0
    assert sc.fb() == expect_status(2)
    sc.clean()


def test_status_redrawn_when_data_or_layout_changes():
    sc = Screen()
    sc.wait_frames(1)
    v = (ctypes.c_uint32 * 11)(1, 9, 41, 5, 1, 3, 2, 26, 0, 40, 1234)
    lib.sim_lcd_set_status(v, bytes(30))
    sc.wait_frames(1)
    t = dict(time_ok=1, hour=9, min=41, sec=5, wday=1, day=3, month=2, year=26, wpm=40, keys=1234)
    assert sc.fb() == expect_status(0, **t)
    s = PS.default_screen()
    s[4:7] = bytes([0x40, 0x10, 0x10])                         # background colour
    lib.sim_lcd_set_screen(bytes(s))
    sc.wait_frames(1)
    assert sc.fb() == expect_status(0, screen=s, **t)
    sc.clean()


def test_font_family_field():
    """colour byte: bits 4-6 pick the family (0-4, 4 = Nixie); 5-7 and bits 3 / 7 are refused"""
    check = PS.lib.status_check_screen
    for color, ok in [(0x42, True), (0x32, True), (0x52, False), (0x72, False), (0x8A, False), (0x0A, False)]:
        s = PS.default_screen()
        s[28:36] = bytes([1, 0, 0, 12, 6, 0, color, 5])          # page 0, widget 0: clock over the whole screen
        r = check(bytes(s))
        assert (r == -1) == ok, (hex(color), r)


def test_numbers_keep_their_width():
    """clock (with seconds) in every family: the hours never move while minutes / seconds change"""
    for fam in range(5):
        for w, h in [(12, 6), (12, 3), (7, 2), (5, 2)]:
            s = PS.default_screen()
            s[28:28 + 96] = bytes(96)
            blank = PS.frame(s[:28] + bytes(96) + s[124:])              # same background, no widget
            s[28:36] = bytes([1, 0, 0, w, h, 2, 2 | fam << 4, 5])
            edges = set()
            for mm, ss in [(10, 11), (11, 18), (17, 19), (18, 41), (59, 0), (41, 11)]:
                fb = PS.frame(s, hour=10, min=mm, sec=ss)
                cols = [x for x in range(240) if any(fb[(y * 240 + x) * 2:(y * 240 + x) * 2 + 2] !=
                                                     blank[(y * 240 + x) * 2:(y * 240 + x) * 2 + 2] for y in range(135))]
                edges.add(cols[0] if cols else None)
            assert len(edges) == 1 and None not in edges, (fam, w, h, edges)


def test_digit_dates_in_digit_only_families():
    """27.11.2026 / 2026-11-27 use the digits of seven-segment and Nixie; word dates fall back to round's letters"""
    def date(fam, fmt):
        s = PS.default_screen()
        s[28:28 + 96] = bytes(96)
        s[28:36] = bytes([2, 0, 0, 12, 6, fmt, 2 | fam << 4, 0])
        return PS.frame(s)
    for fam in (1, 4):
        for fmt in (3, 4):
            assert date(fam, fmt) != date(0, fmt), (fam, fmt)
        for fmt in (0, 1, 2):
            assert date(fam, fmt) == date(0, fmt), (fam, fmt)


def test_status_pages_and_fallback():
    s = PS.default_screen()
    s[28 + 96:28 + 104] = bytes([8, 0, 0, 12, 6, 1, 2, 0])      # page 2: text slot 0 over the whole screen
    s[412:416] = b"HI M"
    for page, npages, shown in [(1, 2, 1), (1, 1, 0), (3, 2, 0)]:
        s[1] = npages
        sc = Screen(page=page, screen=s)
        sc.wait_frames(1)
        assert sc.stats()["shown_page"] == shown, (page, npages)
        assert sc.fb() == expect_status(0, shown, s), (page, npages)
        sc.clean()


def test_backlight_after_first_picture():
    sc = Screen()
    sc.wait_frames(1)
    t_done = sc.now
    assert sc.stats()["backlight"] == 0
    sc.until(lambda: sc.stats()["backlight"] == 1)
    assert sc.now - t_done >= 99
    sc.clean()


def test_animation_frames_in_order_and_timed():
    for page, n1, n2 in [(ANIM1, 45, 24), (ANIM2, 45, 24), (ANIM2, 3, 4), (ANIM1, 2, 0)]:
        sc = Screen(page=page, n1=n1, n2=n2, delay=150)
        base = 0x3B if page == ANIM1 else 0x3B + n1
        n = n1 if page == ANIM1 else n2
        starts = []
        for k in range(n + 2):                   # wraps around to frame 0
            sc.wait_frames(1)
            starts.append(sc.now)
            assert sc.fb() == expect_block(IMG, base + k % n), (page, k)
        gaps = [b - a for a, b in zip(starts, starts[1:])]
        assert min(gaps) >= 150 - 1, gaps        # never faster than the delay
        assert max(gaps) <= 150 + 5, gaps        # and not much slower (a frame draws in < 150 ms here)
        sc.clean()


def test_settings_delay_overrides_stock_and_is_clamped():
    for sdelay, want in [(300, 300), (5, 10), (5000, 2000)]:
        sc = Screen(page=ANIM1, delay=100, sdelay=sdelay)
        sc.wait_frames(1)
        a = sc.now
        sc.wait_frames(1)
        assert sc.now - a >= want - 1
        if want >= 200:
            assert sc.now - a <= want + 5, (sdelay, sc.now - a)
        sc.clean()


def test_boot_animation_then_page():
    sc = Screen(boot=1, page=0, delay=100)
    assert sc.stats()["booting"] == 1
    for k in range(50):
        sc.wait_frames(1)
        assert sc.fb() == expect_block(IMG, 0x09 + k), k
    sc.until(lambda: sc.stats()["booting"] == 0)
    sc.wait_frames(1)
    assert sc.fb() == expect_status(0)
    assert sc.stats()["shown_page"] == 0
    sc.clean()


def test_boot_animation_off():
    sc = Screen(boot=0, page=ANIM1)
    sc.wait_frames(1)
    assert sc.fb() == expect_block(IMG, 0x3B)
    sc.clean()


def test_page_key_during_boot_skips_it():
    sc = Screen(boot=1, page=0)
    sc.wait_frames(3)
    sc.page = ANIM1
    sc.tick()
    assert sc.stats()["booting"] == 0
    sc.wait_frames(1)
    assert sc.fb() == expect_block(IMG, 0x3B)
    sc.clean()


def test_page_change_mid_frame_is_clean():
    sc = Screen(page=ANIM1)
    sc.wait_frames(1)
    rnd = random.Random(5)
    for _ in range(30):
        sc.tick(rnd.randrange(1, 200))
        sc.page = rnd.choice([0, ANIM1, ANIM2])
        sc.leds = rnd.randrange(8)
    sc.page, sc.leds = 0, 2
    sc.tick(300)                                 # whatever was being drawn finishes, the page settles
    assert sc.fb() == expect_status(2)
    sc.page = ANIM2
    sc.wait_frames(1)
    assert sc.fb() == expect_block(IMG, 0x3B + 45)
    sc.clean()


def test_empty_animation_shows_status():
    sc = Screen(page=ANIM2, n1=45, n2=0)
    sc.wait_frames(1)
    assert sc.fb() == expect_status(0) and sc.stats()["shown_page"] == 0
    sc.clean()


def test_page_step_skips_empty():
    step = lib.sim_lcd_page_step
    P = [0, 1, 2, 3, 4, 5]
    assert [step(p, 1, 45, 24, 1) for p in P] == [4, 4, 4, 4, 5, 0]          # one status page, both animations
    assert [step(p, -1, 45, 24, 1) for p in P] == [5, 0, 0, 0, 0, 4]
    assert [step(p, 1, 45, 24, 3) for p in P] == [1, 2, 4, 4, 5, 0]          # three status pages
    assert [step(p, -1, 45, 24, 3) for p in P] == [5, 0, 1, 2, 2, 4]
    assert [step(p, 1, 45, 0, 2) for p in P] == [1, 4, 4, 4, 0, 0]          # an empty animation is skipped
    assert [step(p, 1, 0, 0, 1) for p in P] == [0, 0, 0, 0, 0, 0]
    assert step(9, 1, 45, 24, 4) == 1


def test_erased_flash_status_page_still_works():
    """the status page needs nothing from the external flash; an animation of erased frames draws erased frames"""
    img = b"\xff" * 0x800000
    sc = Screen(img)
    sc.wait_frames(1)
    assert sc.fb() == expect_status(0)
    sc.page = ANIM1
    sc.wait_frames(1)
    assert sc.fb() == b"\xff" * FRAME
    sc.clean()


def test_dump_reads_during_dma_dont_break_the_picture():
    sc = Screen(page=ANIM1)
    buf = ctypes.create_string_buffer(56)
    rnd = random.Random(9)
    target = sc.stats()["frames"] + 3
    while sc.stats()["frames"] < target:
        sc.tick()
        a = rnd.randrange(0, 0x800000 - 56)
        assert lib.sim_lcd_bus_read(a, buf, 56) == 0
        assert buf.raw == IMG[a:a + 56]
    sc.wait_frames(1)
    assert sc.fb() == expect_block(IMG, 0x3B + 3)
    sc.clean()


def test_bus_read_refuses_out_of_range():
    Screen()
    buf = ctypes.create_string_buffer(64)
    assert lib.sim_lcd_bus_read(0x800000, buf, 1) == -1
    assert lib.sim_lcd_bus_read(0x7FFFFF, buf, 2) == -1
    assert lib.sim_lcd_bus_read(0, buf, 0) == -1
    assert lib.sim_lcd_bus_read(0x7FFFFF, buf, 1) == 0


def test_flash_never_sees_anything_but_reads():
    """Long mixed run on the real image: the flash model counts every non-read command."""
    name, img = IMAGES[-1]
    sc = Screen(img, boot=1, page=0)
    rnd = random.Random(1)
    for _ in range(200):
        sc.tick(rnd.randrange(1, 120))
        if rnd.random() < 0.3:
            sc.page = rnd.choice([0, ANIM1, ANIM2])
        if rnd.random() < 0.3:
            sc.leds ^= 2
    s = sc.stats()
    assert s["frames"] > 50 and s["flash_cmds"] > 50 and s["flash_bad"] == 0, (name, s)   # status pages read no flash
    sc.clean()


def test_whole_frame_by_dma_and_fast():
    """Pixels move in two DMA transfers per picture, and with a short delay the screen keeps up ~10 fps."""
    sc = Screen(page=ANIM1, sdelay=10)
    sc.wait_frames(1)
    d0, t0 = sc.stats()["dma_n"], sc.now
    sc.wait_frames(10)
    s = sc.stats()
    assert s["dma_n"] - d0 == 20, s["dma_n"] - d0
    fps = 10 * 1000 / (sc.now - t0)
    assert fps >= 9.5, fps                       # 2 x 64,800 bytes at 12 MHz = ~91 ms per frame
    sc.clean()


def test_cpu_only_port_still_works():
    """A port without DMA (xfer_start = 0) draws the same pictures."""
    sc = Screen(page=0, port=2)
    sc.wait_frames(1)
    assert sc.fb() == expect_status(0)
    sc.page = ANIM2
    sc.wait_frames(1)
    assert sc.fb() == expect_block(IMG, 0x3B + 45)
    assert sc.stats()["dma_n"] == 0
    sc.clean()


def test_fonts_generated_up_to_date():
    """lcd_font.c and webui/ui/fonts.js are what gen_font.py makes now (the page's preview uses the same glyphs)"""
    import subprocess
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "gen_font.py"), "--check"])
    assert r.returncode == 0, "fonts are stale: run python firmware/host/gen_font.py"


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
    print(f"{len(tests) - failed}/{len(tests)} passed ({', '.join(n for n, _ in IMAGES)})")
    sys.exit(1 if failed else 0)
