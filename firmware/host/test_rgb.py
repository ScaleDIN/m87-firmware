"""Host tests for firmware/src/rgb_core.c: colours, the two effects, the zones (edge lights, middle strip), the current
cap, the LED bit encoding, the frame task against a fake LED port (supply switch, DMA busy), the LED finder, the Fn
shortcuts and the RGB settings (bytes 487-511).

    firmware/host/build_sim.sh      then:  python firmware/host/test_rgb.py
"""
import ctypes
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_cfg as C  # noqa: E402  (same DLL and helpers)
import test_kb as T  # noqa: E402

lib = C.lib
U8 = ctypes.c_char_p
for fn, args, res in [("sim_rgb_init", [ctypes.c_int], None), ("sim_rgb_task", [ctypes.c_uint32, U8], None),
                      ("sim_rgb_state", [ctypes.POINTER(ctypes.c_int)], None), ("sim_rgb_last", [U8], None),
                      ("sim_rgb_render", [U8, ctypes.c_uint32, U8], None), ("sim_rgb_cap", [U8, ctypes.c_int], ctypes.c_int),
                      ("sim_rgb_encode", [U8, U8], None), ("sim_rgb_hsv", [ctypes.c_int] * 3 + [U8], None),
                      ("sim_rgb_key", [U8, ctypes.c_int], ctypes.c_int), ("sim_rgb_check", [U8], ctypes.c_int),
                      ("sim_rgb_defaults", [U8], None), ("sim_cfg_set_rgb", [U8, ctypes.c_int], None),
                      ("sim_rgb_offset", [], ctypes.c_int), ("sim_rgb_size", [], ctypes.c_int),
                      ("sim_rgb_test", [ctypes.c_int, ctypes.c_uint32], ctypes.c_int),
                      ("sim_rgb_indicator", [ctypes.c_int, U8], None),
                      ("sim_pre_wipe", [], None), ("sim_pre_init", [], None), ("sim_pre_flash", [U8], None),
                      ("sim_pre_stats", [ctypes.POINTER(ctypes.c_int)], None),
                      ("sim_pre_report", [U8, ctypes.c_int, U8], ctypes.c_int), ("sim_pre_apply", [ctypes.c_int, U8], ctypes.c_int),
                      ("sim_pre_step", [ctypes.c_int, ctypes.c_int], ctypes.c_int),
                      ("sim_rgb_press", [ctypes.c_int, ctypes.c_uint32], None), ("sim_pre_set", [U8], None),
                      ("sim_rgb2_defaults", [U8, U8], None), ("sim_rgb2_check", [U8], ctypes.c_int), ("sim_pop_press", [], ctypes.c_int),
                      ("sim_rgb_frame", [U8, ctypes.c_uint32, U8], None),
                      ("sim_rgb_intro_start", [ctypes.c_uint32, ctypes.c_uint32], None),
                      ("sim_rgb_intro_playing", [], ctypes.c_int)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

N, NB, OFF, RS = 104, 104 * 24, 487, 25
TOG, MOD, RMOD, HUI, HUD, SAI, SAD, VAI, VAD, SPI, SPD = range(0x7820, 0x782B)


def rgb(on=1, effect=0, hue=0, sat=0, bright=255, speed=2, power=0, ver=1, zones=((0, 0, 0),) * 3, where=None, wb=(0, 0, 0)):
    """where: {led 84-103: zone 1-3}"""
    m = bytearray(5)
    for led, z in (where or {}).items():
        k = led - 84
        m[k // 4] |= z << (2 * (k % 4))
    return bytes([ver, on, effect, hue, sat, bright, speed, power]) + bytes(sum(map(list, zones), [])) + bytes(m) + bytes(wb)


def rgb2(r, **kw):
    """the second block: rgb2_defaults() of r (as the keyboard fills it in), then any of range, bg_hue, bg_sat,
    bg_bright, dist, fade"""
    b = ctypes.create_string_buffer(64)
    lib.sim_rgb2_defaults(bytes(r[:RS]), b)
    v = bytearray(b.raw[:64])
    for k, x in kw.items():
        v[["ver", "range", "bg_hue", "bg_sat", "bg_bright", "dist", "fade"].index(k)] = x
    return bytes(v)


def full(r):
    return bytes(r) if len(r) > RS else bytes(r) + rgb2(r)


def task(ms, r):
    lib.sim_rgb_task(ms, full(r))


def defaults():
    b = ctypes.create_string_buffer(RS)
    lib.sim_rgb_defaults(b)
    return b.raw


def render(r, ms=0):
    b = ctypes.create_string_buffer(N * 3)
    lib.sim_rgb_render(full(r), ms, b)
    return b.raw


def cap(px, power):
    b = ctypes.create_string_buffer(bytes(px), N * 3)
    ma = lib.sim_rgb_cap(b, power)
    return ma, b.raw[:N * 3]


def encode(px):
    out = ctypes.create_string_buffer(NB)
    lib.sim_rgb_encode(bytes(px), out)
    return out.raw


def hsv(h, s, v):
    b = ctypes.create_string_buffer(3)
    lib.sim_rgb_hsv(h, s, v, b)
    return tuple(b.raw)


def key(r, code):
    b = ctypes.create_string_buffer(bytes(r), RS)
    changed = lib.sim_rgb_key(b, code)
    return changed, b.raw[:RS]


def state():
    s = (ctypes.c_int * 7)()
    lib.sim_rgb_state(s)
    return dict(zip("power changes sends off_sends busy_sends bad_len ma".split(), s))


def last():
    b = ctypes.create_string_buffer(NB)
    lib.sim_rgb_last(b)
    return b.raw


def run(r, t0, t1, step=1):
    for ms in range(t0, t1, step):
        task(ms, r)


def decode(buf):
    """encoded frame -> [(r, g, b)] (WS2812 order green, red, blue)"""
    out = []
    for i in range(N):
        v = []
        for j in range(3):
            bits = buf[(i * 3 + j) * 8:(i * 3 + j + 1) * 8]
            assert all(b in (0xC0, 0xF0) for b in bits), bits
            v.append(sum(1 << (7 - k) for k, b in enumerate(bits) if b == 0xF0))
        out.append((v[1], v[0], v[2]))
    return out


# ---------------------------------------------------------------------------- settings
def test_settings_layout_and_defaults():
    assert lib.sim_rgb_offset() == OFF and lib.sim_settings_size() == 1088 and lib.sim_rgb_size() == RS == 512 - OFF
    d = defaults()
    board = {**{i: 3 for i in range(84, 89)}, **{i: 2 for i in range(89, 96)}, **{i: 1 for i in range(96, 103)}}
    assert d == rgb(on=1, effect=2, sat=255, bright=128, where=board), d   # on, rainbow wave, half, medium speed, safe cap, LED places
    assert lib.sim_rgb_check(d) == -1
    C.fresh()
    assert C.live()[OFF:OFF + RS] == d
    assert C.info()["proto"] == 20


def test_bad_values_rejected():
    for i, v in [(0, 2), (1, 2), (2, 8), (6, 5), (7, 3), (8, 5), (11, 5), (14, 9)]:
        r = bytearray(defaults())
        r[i] = v
        assert lib.sim_rgb_check(bytes(r)) == i, (i, v)
        C.fresh()
        s = bytearray(C.settings())
        s[OFF + i] = v
        st, seq, bad = C.apply(bytes(s))
        assert (st, bad) == (3, 247 + i), (i, st, bad)


def test_record_from_before_rgb_gets_defaults():
    """v0.7 records have zeros at 487-494: they load with the RGB defaults, and an APPLY from an older page (zeros
    there) is accepted the same way."""
    C.fresh()
    d = bytearray(C.read_all(1)[:1024])                    # a version 2 record (1024 bytes)
    d[OFF:OFF + RS] = bytes(RS)
    d[C.KNOB_OFF] = 4
    rec = struct.pack("<IHHII", 0x5338374D, 2, 1024, 9, zlib.crc32(bytes(d))) + bytes(d)
    f = bytearray(b"\xff" * 2 * C.SECTOR)
    f[:len(rec)] = rec
    lib.sim_flash_set(bytes(f))
    C.boot()
    assert C.info()["source"] == 1 and C.live()[C.KNOB_OFF] == 4
    assert C.live()[OFF:OFF + RS] == defaults()
    st, seq, bad = C.apply(bytes(d) + bytes(64))         # an older page: zeros in the second block too
    assert st == 0 and C.live()[OFF:OFF + RS] == defaults()
    assert C.live()[1024:1088] == rgb2(defaults()), "second block filled in from the first"


def test_rgb_saved_and_loaded():
    C.fresh()
    s = bytearray(C.settings())
    s[OFF:OFF + RS] = rgb(on=1, effect=1, hue=170, sat=255, bright=200, speed=4, power=1)
    assert C.apply(bytes(s))[0] == 0
    C.boot()
    assert C.live()[OFF:OFF + RS] == rgb(on=1, effect=1, hue=170, sat=255, bright=200, speed=4, power=1)


# ---------------------------------------------------------------------------- Fn shortcuts
def test_fn_keys():
    r = bytearray(defaults())
    r[1], r[2], r[4] = 0, 0, 0                             # from off, solid, white (the defaults before 0.12.3)
    c, r = key(r, TOG)
    assert c and r[1] == 1
    c, r2 = key(r, TOG)
    assert r2[1] == 0
    c, r = key(r, MOD)
    assert r[2] == 1 and r[1] == 1
    for want in (2, 3, 4, 5, 6, 7, 0):                     # through all 8 effects (7 = custom scene) and round
        c, r = key(r, MOD)
        assert r[2] == want
    c, r = key(r, RMOD)
    assert r[2] == 7
    c, r = key(r, HUD)
    assert r[3] == 240                                     # wraps round the wheel
    c, r = key(r, HUI)
    assert r[3] == 0
    for _ in range(10):
        c, r = key(r, VAI)
    assert r[5] == 255
    c, r = key(r, VAI)
    assert c == 0, "no change at the top"
    for _ in range(10):
        c, r = key(r, VAD)
    assert r[5] == 0
    for _ in range(10):
        c, r = key(r, SPI)
    assert r[6] == 4
    for _ in range(10):
        c, r = key(r, SPD)
    assert r[6] == 0
    for _ in range(10):
        c, r = key(r, SAI)
    assert r[4] == 255
    c, r = key(r, SAD)
    assert r[4] == 223
    assert lib.sim_rgb_check(r) == -1
    assert key(r, 0x0004) == (0, r)


def test_fn_rgb_keys_are_vendor_events_and_send_nothing():
    C.fresh()
    codes = {lib.sim_keymap(1, i): i for i in range(105)}
    for code in (TOG, MOD, HUI, VAI, VAD, SPI, SPD):
        assert code in codes, hex(code)
        T.press(T.FN)
        T.press(codes[code])
        T.release(codes[code])
        T.release(T.FN)
        assert lib.sim_pop_vendor() == code
    assert lib.sim_pop_vendor() == -1
    assert all(r == bytes(8) for r in T.kb_reports()), "RGB keys must not reach the host"


def test_fn_change_saved_after_quiet_time():
    C.fresh()
    e0 = C.stats()["erases"]
    lib.sim_cfg_set_rgb(rgb(on=1, bright=96), 1000)
    assert C.live()[OFF:OFF + RS] == rgb(on=1, bright=96)
    lib.sim_cfg_set_rgb(rgb(on=1, bright=64), 3000)
    lib.sim_cfg_poll(12999)
    assert C.stats()["erases"] == e0
    lib.sim_cfg_poll(13000)
    assert C.stats()["erases"] == e0 + 1
    C.boot()
    assert C.live()[OFF:OFF + RS] == rgb(on=1, bright=64)
    lib.sim_cfg_set_rgb(rgb(on=1, bright=64, power=9), 0)   # invalid: ignored
    lib.sim_cfg_poll(20000)
    assert C.live()[OFF:OFF + RS] == rgb(on=1, bright=64) and C.stats()["erases"] == e0 + 1


# ---------------------------------------------------------------------------- colours and effects
def test_hsv():
    assert hsv(0, 255, 255) == (255, 0, 0)
    assert hsv(85, 255, 255)[1] == 255 and hsv(85, 255, 255)[0] < 8
    assert hsv(170, 255, 255)[2] == 255 and hsv(170, 255, 255)[1] < 8
    assert hsv(123, 0, 200) == (200, 200, 200), "saturation 0 = white"
    assert hsv(40, 255, 0) == (0, 0, 0)
    for h in range(256):
        c = hsv(h, 255, 255)
        assert max(c) == 255 and min(c) == 0, (h, c)


def test_render_off_and_solid():
    assert render(rgb(on=0)) == bytes(N * 3)
    assert render(rgb(bright=0)) == bytes(N * 3)
    assert render(rgb(bright=255)) == bytes([255] * N * 3)
    px = render(rgb(hue=0, sat=255, bright=255))
    assert px == bytes([255, 0, 0] * N)
    low = render(rgb(bright=1))
    assert low[0] == 1, "the lowest brightness still lights"
    half = render(rgb(bright=128))[0]
    assert 50 < half < 80, half                             # squared: half the setting is about a quarter


def test_breathe_rises_and_falls():
    for speed, per in [(0, 6000), (2, 3000), (4, 1200)]:
        r = rgb(effect=1, bright=255, speed=speed)
        vals = [render(r, ms)[0] for ms in range(0, per, per // 60)]
        assert vals[0] == 0 and max(vals) == 255, (speed, vals)
        peak = vals.index(255)
        assert 25 <= peak <= 35
        assert all(a <= b for a, b in zip(vals[:peak], vals[1:peak + 1])), "rises smoothly"
        assert all(a >= b for a, b in zip(vals[peak:], vals[peak + 1:])), "falls smoothly"
        assert render(r, per)[0] == 0, "periodic"


# ---------------------------------------------------------------------------- current cap
def test_cap():
    white = bytes([255] * N * 3)
    ma, px = cap(white, 2)
    assert px == white and ma == N * 3 * 12, "no cap"
    for power, limit in [(0, 300), (1, 600)]:
        ma, px = cap(white, power)
        assert limit - 15 <= ma <= limit, (power, ma)
        assert len(set(px)) == 1, "scaled evenly"
    red = bytes([255, 0, 0] * N)
    ma, px = cap(red, 0)
    assert ma <= 300 and px[1::3] == bytes(N) and px[2::3] == bytes(N), "hue kept"
    dim = bytes([20] * N * 3)
    assert cap(dim, 0) == (round(20 * N * 3 * 12 / 255), dim), "under the cap: unchanged"
    assert cap(bytes(N * 3), 0) == (0, bytes(N * 3))


# ---------------------------------------------------------------------------- encoding
def test_encode():
    px = bytearray(N * 3)
    px[0:3] = bytes([0x80, 0x01, 0xA5])                     # LED 0: r, g, b
    buf = encode(px)
    assert len(buf) == NB
    assert buf[0:8] == bytes([0xC0] * 7 + [0xF0]), "green first, MSB first"
    assert buf[8:16] == bytes([0xF0] + [0xC0] * 7), "then red"
    assert buf[16:24] == bytes([0xF0, 0xC0, 0xF0, 0xC0, 0xC0, 0xF0, 0xC0, 0xF0]), "then blue"
    assert set(buf[24:]) == {0xC0}
    assert decode(buf)[0] == (0x80, 0x01, 0xA5)


# ---------------------------------------------------------------------------- the task
def test_task_off_never_powers():
    lib.sim_rgb_init(3)
    run(rgb(on=0), 0, 3000, 7)
    s = state()
    assert s["power"] == 0 and s["sends"] == 0


def test_task_solid_power_then_frame_then_refresh():
    lib.sim_rgb_init(3)
    r = rgb(hue=0, sat=255, bright=255)
    task(100, r)
    s = state()
    assert s["power"] == 1 and s["sends"] == 0, "supply first"
    task(101, r)
    assert state()["sends"] == 0, "a moment for the supply"
    task(102, r)
    assert state()["sends"] == 1
    assert all(c == decode(last())[0] for c in decode(last()))
    assert decode(last())[0][1:] == (0, 0) and state()["ma"] <= 300
    run(r, 103, 1102)
    assert state()["sends"] == 1, "a still frame isn't resent before the refresh"
    run(r, 1102, 1103)
    assert state()["sends"] == 2
    r2 = rgb(hue=170, sat=255, bright=40)
    task(1200, r2)
    assert state()["sends"] == 3, "a change is sent at once"
    assert decode(last())[0][2] == 6 and decode(last())[0][:2] == (0, 0)
    s = state()
    assert s["off_sends"] == 0 and s["busy_sends"] == 0 and s["bad_len"] == 0


def test_task_breathe_50fps_and_never_while_busy():
    lib.sim_rgb_init(4)
    r = rgb(effect=1, bright=255)
    run(r, 0, 10002)
    s = state()
    assert 490 <= s["sends"] <= 501, s
    assert s["busy_sends"] == 0 and s["off_sends"] == 0
    lib.sim_rgb_init(30)                                    # a slow port: frames wait for it, never overlap
    run(r, 0, 1000)
    assert state()["busy_sends"] == 0 and state()["sends"] > 20


def test_task_turning_off_sends_dark_then_cuts_power():
    lib.sim_rgb_init(3)
    on = rgb(bright=255)
    run(on, 0, 10)
    n = state()["sends"]
    run(rgb(on=0, bright=255), 10, 30)
    s = state()
    assert s["sends"] == n + 1 and set(last()) == {0xC0}, "one dark frame"
    assert s["power"] == 0 and s["off_sends"] == 0
    run(rgb(on=0), 30, 3000, 10)
    assert state()["sends"] == n + 1 and state()["changes"] == 2
    run(on, 3000, 3010)
    assert state()["power"] == 1 and state()["sends"] == n + 2, "back on"


# ---------------------------------------------------------------------------- zones and the LED finder
EDGE_L, EDGE_R, MID = list(range(89, 96)), list(range(96, 103)), [84, 85, 86, 87, 88]


def px_of(buf, led):
    return tuple(buf[led * 3:led * 3 + 3])


def test_zones_default_follow_keys():
    """zeros in 495-511 (the first v0.8 settings): every LED, placed or not, shows the key colour"""
    r = rgb(hue=85, sat=255, where={84: 3, 95: 1})
    px = render(r)
    assert all(px_of(px, i) == px_of(px, 0) for i in range(N))


def test_zones_own_colour_breathe_and_off():
    where = {**{i: 1 for i in EDGE_L}, **{i: 2 for i in EDGE_R}, **{i: 3 for i in MID}}
    r = rgb(hue=0, sat=255, bright=255, zones=((1, 170, 255), (3, 0, 0), (2, 85, 255)), where=where)
    px = render(r, 1500)                                   # speed 2: 3 s breath, 1.5 s = the top
    red, blue = (255, 0, 0), hsv(170, 255, 255)
    assert all(px_of(px, i) == red for i in range(84)), "keys"
    assert all(px_of(px, i) == blue for i in EDGE_L), "left: own colour"
    assert all(px_of(px, i) == (0, 0, 0) for i in EDGE_R), "right: off"
    assert all(px_of(px, i) == hsv(85, 255, 255) for i in MID), "middle: breathing, at its top"
    assert all(px_of(render(r, 0), i) == (0, 0, 0) for i in MID), "middle: breathing, at its bottom"
    assert px_of(px, 103) == red, "unplaced: follows the keys"
    assert render(rgb(on=0, zones=((1, 170, 255),) * 3, where=where)) == bytes(N * 3), "the switch turns all off"


def test_zone_breathing_animates_a_solid_board():
    lib.sim_rgb_init(3)
    r = rgb(zones=((2, 0, 255), (0, 0, 0), (0, 0, 0)), where={90: 1})
    run(r, 0, 2002)
    assert 95 <= state()["sends"] <= 101


def test_led_finder():
    lib.sim_rgb_init(3)
    off = rgb(on=0)
    run(off, 0, 100)
    assert state()["sends"] == 0
    assert lib.sim_rgb_test(97, 100) == 97
    run(off, 100, 104)
    lit = [i for i, c in enumerate(decode(last())) if c != (0, 0, 0)]
    assert lit == [97] and decode(last())[97] == (64, 64, 64), "only that LED, white, even with the lights off"
    assert lib.sim_rgb_test(12, 200) == 12
    run(off, 200, 202)
    assert [i for i, c in enumerate(decode(last())) if c != (0, 0, 0)] == [12]
    n = state()["sends"]
    run(off, 202, 10199)
    assert state()["sends"] <= n + 10, "a test frame is still: refreshed once a second"
    run(off, 10200, 10240)
    assert set(last()) == {0xC0} and state()["power"] == 0, "10 s without a command: back to normal (off)"
    on = rgb(hue=0, sat=255)
    lib.sim_rgb_test(5, 20000)
    run(on, 20000, 20003)
    assert [i for i, c in enumerate(decode(last())) if c != (0, 0, 0)] == [5]
    assert lib.sim_rgb_test(255, 20010) == -1
    run(on, 20010, 20013)
    assert all(c == (255, 0, 0) or c[0] < 255 for c in decode(last())) and decode(last())[50][1:] == (0, 0)
    assert len({c for c in decode(last())}) == 1, "ended: the normal frame"
    s = state()
    assert s["off_sends"] == 0 and s["busy_sends"] == 0



def test_bluetooth_key_indicator():
    """v0.10: the host key (Q = LED 31) blinks blue over everything, also with the lighting off; cleared = normal"""
    lib.sim_rgb_init(3)
    off = rgb(on=0)
    run(off, 0, 50)
    assert state()["sends"] == 0
    lib.sim_rgb_indicator(31, bytes([0, 0, 200]))
    run(off, 50, 60)
    lit = [i for i, c in enumerate(decode(last())) if c != (0, 0, 0)]
    assert lit == [31] and decode(last())[31] == (0, 0, 200), (lit, decode(last())[31])
    lib.sim_rgb_indicator(31, bytes([0, 0, 0]))            # blink: dark half
    run(off, 60, 70)
    assert all(c == (0, 0, 0) for c in decode(last())) and state()["power"] == 1
    on = rgb(hue=0, sat=255)
    lib.sim_rgb_indicator(32, bytes([0, 0, 200]))
    run(on, 70, 80)
    px = decode(last())
    assert px[32][:2] == (0, 0) and px[32][2] > 0 and px[31][0] > 0, "drawn over the lit effect (power cap applies)"
    lib.sim_rgb_indicator(-1, bytes(3))
    run(off, 80, 100)
    assert set(last()) == {0xC0} and state()["power"] == 0, "cleared with the lighting off: dark, supply off"


def test_colour_balance():
    px = render(rgb(bright=255, wb=(0, 0, 51)))
    assert px_of(px, 0) == (255, 255, 204) and px_of(px, 100) == (255, 255, 204), "blue taken down a fifth"
    px = render(rgb(hue=0, sat=255, bright=255, wb=(255, 0, 0)))
    assert px_of(px, 0) == (0, 0, 0), "red off"
    r = rgb(bright=255, wb=(10, 20, 30), zones=((1, 85, 255), (0, 0, 0), (0, 0, 0)), where={90: 1})
    assert px_of(render(r), 90) == (0, 235, 0) and px_of(render(r), 0) == (245, 235, 225), "zones too"
    assert lib.sim_rgb_check(rgb(wb=(255, 255, 255))) == -1



# ---------------------------------------------------------------------------- position effects
WAVE, SPIRAL, REACTIVE, RIPPLE, STARS = 2, 3, 4, 5, 6
ESC, SPACE, RIGHT = 0, 83, 89                               # key indices; LEDs 0, 72, 82


def leds(px):
    return [px_of(px, i) for i in range(N)]


def test_wave_runs_left_to_right():
    r = rgb(effect=WAVE, sat=255, bright=255)
    a = leds(render(r, 0))
    assert a[0] != a[12], "Esc and F12 differ in colour"
    assert len(set(a[:84])) > 20, "a spread of colours"
    assert leds(render(r, 4000)) == a, "speed 3: one turn in 4 s"
    assert leds(render(r, 1000)) != a, "it moves"
    assert all(max(c) == 255 for c in a[:103]), "full brightness everywhere"


def test_spiral_turns_round_the_centre():
    r = rgb(effect=SPIRAL, sat=255, bright=255)
    a = leds(render(r, 0))
    assert len(set(a[:84])) > 20 and leds(render(r, 4000)) == a and leds(render(r, 2000)) != a


def test_reactive_key_lights_and_fades():
    r = rgb(effect=REACTIVE, hue=0, sat=255, bright=255)
    render(r, 0)
    dim = px_of(render(r, 10), 0)
    assert 0 < dim[0] < 10 and dim[1:] == (0, 0), "a dim board under the effect"
    lib.sim_rgb_press(ESC, 20)
    px = render(r, 20)
    assert px_of(px, 0)[0] >= 245 and px_of(px, 0)[1:] == (0, 0) and px_of(px, 1) == dim, "only the pressed key"
    assert dim[0] < px_of(render(r, 520), 0)[0] < 255, "fading"
    assert px_of(render(r, 1100), 0) == dim, "speed 3: gone after 1 s"
    lib.sim_rgb_press(13, 1200)                             # the PrtSc slot: no LED, nothing happens
    assert len(set(leds(render(r, 1200))[:103])) == 1


def test_ripple_spreads_from_the_key():
    r = rgb(effect=RIPPLE, hue=170, sat=255, bright=255)
    render(r, 0)
    lib.sim_rgb_press(ESC, 100)
    near, far = 1, 12                                      # F1 (next to Esc), F12 (far right)
    early, late = render(r, 250), render(r, 1650)           # speed 3: 36 quarter keys/s, F12 is 56 away
    assert px_of(early, near)[2] > px_of(late, near)[2], "the ring passes F1 first"
    assert px_of(late, far)[2] > px_of(early, far)[2], "and reaches F12 later"
    quiet = render(r, 6000)
    assert len(set(leds(quiet)[:103])) == 1, "after a while only the dim board"


def test_starlight_twinkles():
    r = rgb(effect=STARS, hue=40, sat=200, bright=255)
    render(r, 0)
    lit = 0
    for t in range(20, 2000, 20):
        px = render(r, t)
        base = min(leds(px)[:103])
        lit = max(lit, sum(1 for c in leds(px)[:103] if c > base))
    assert 3 <= lit <= 40, lit


def test_new_effect_starts_clean():
    r = rgb(effect=REACTIVE, bright=255)
    render(r, 0)
    lib.sim_rgb_press(ESC, 10)
    render(rgb(effect=RIPPLE, bright=255), 20)
    px = render(r, 30)
    assert px_of(px, 0) == px_of(px, 1), "the old glow is gone"


def test_edge_chase():
    where = {**{i: 3 for i in range(84, 89)}, **{i: 2 for i in range(89, 96)}, **{i: 1 for i in range(96, 103)}}
    r = rgb(bright=255, zones=((4, 85, 255), (4, 85, 255), (4, 85, 255)), where=where)
    def lit(t):
        px = render(r, t)
        return {i: px_of(px, i)[1] for i in range(84, 103) if px_of(px, i)[1]}      # 103 is unplaced
    a = lit(0)
    assert a and max(a, key=a.get) == 89 and 2 <= len(a) <= 6, a   # the head on the ring's start, a short tail
    b = lit(3000 * 3 // 19 + 20)                                    # speed 3: once round in 3 s; 3 LEDs on
    assert max(b, key=b.get) == 92, b
    assert all(px_of(render(r, 0), i) == (255, 255, 255) for i in range(84)), "keys as set"


def zx(r, zones):
    """r with the second block's per-zone extras (protocol 16): zones = [(bright, speed, flags)] * 3"""
    v = bytearray(full(r))
    for z, t in enumerate(zones):
        v[RS + 8 + 3 * z:RS + 11 + 3 * z] = bytes(t)
    return bytes(v)


def test_zone_own_brightness_and_keys_dark():
    where = {i: 1 for i in range(96, 103)}
    base = rgb(bright=0, zones=((1, 85, 255), (0, 0, 0), (0, 0, 0)), where=where)
    assert render(base, 0) == bytes(N * 3), "keys at 0 and the zone following them: all dark, as before"
    px = render(zx(base, [(128, 0, 0), (0, 0, 0), (0, 0, 0)]), 0)
    assert all(px_of(px, i)[1] > 0 for i in range(96, 103)), "the zone keeps its own brightness"
    assert all(px_of(px, i) == (0, 0, 0) for i in range(84)), "the keys stay dark"
    full_ = render(rgb(bright=255, zones=((1, 85, 255), (0, 0, 0), (0, 0, 0)), where=where), 0)
    half = render(zx(rgb(bright=255, zones=((1, 85, 255), (0, 0, 0), (0, 0, 0)), where=where), [(128, 0, 0)] + [(0, 0, 0)] * 2), 0)
    assert px_of(half, 96)[1] < px_of(full_, 96)[1] and px_of(half, 0) == px_of(full_, 0)


def test_zone_chase_own_speed_and_reverse():
    where = {**{i: 3 for i in range(84, 89)}, **{i: 2 for i in range(89, 96)}, **{i: 1 for i in range(96, 103)}}
    r = rgb(bright=255, zones=((4, 85, 255), (4, 85, 255), (4, 85, 255)), where=where)
    def head(rr, t):
        px = render(rr, t)
        a = {i: px_of(px, i)[1] for i in range(84, 103) if px_of(px, i)[1]}
        return max(a, key=a.get)
    t = 3000 * 3 // 19 + 20
    assert head(r, t) == 92
    assert head(zx(r, [(0, 4, 0)] * 3), 0) == 89                   # every speed starts at the ring.s start
    assert head(zx(r, [(0, 3, 0)] * 3), t) == 92, "own speed 3 (index 2) = the keys' speed here"
    assert head(zx(r, [(0, 1, 0)] * 3), t) != 92, "own speed 1: slower"
    rev = [head(zx(r, [(0, 0, 1)] * 3), x) for x in (0, t)]
    fwd = [head(r, x) for x in (0, t)]
    assert rev != fwd, (rev, fwd)


def test_zone_extras_checked():
    r = rgb()
    lib.sim_rgb2_check.restype = ctypes.c_int
    ok = rgb2(r)
    assert lib.sim_rgb2_check(ok) == -1
    for off, val in ((9, 6), (10, 2), (17, 9), (18, 4), (18, 101), (19, 2), (20, 1)):   # 17-19 start-up, 20+ reserved
        v = bytearray(ok); v[off] = val
        assert lib.sim_rgb2_check(bytes(v)) >= 0, (off, val)


def test_presses_reach_the_lighting():
    C.fresh()
    while lib.sim_pop_press() >= 0:
        pass
    T.press(ESC); T.release(ESC); T.press(SPACE)
    assert [lib.sim_pop_press(), lib.sim_pop_press(), lib.sim_pop_press()] == [ESC, SPACE, -1]
    T.release(SPACE)


# ---------------------------------------------------------------------------- presets on the keyboard
def pre(cmd, payload):
    rep = bytes([5, cmd, len(payload), 0]) + bytes(payload)
    rep += bytes(64 - len(rep))
    out = ctypes.create_string_buffer(64)
    assert lib.sim_pre_report(rep, 64, out) == 1, "one reply"
    o = out.raw
    assert o[0] == 5 and o[1] == cmd
    return o[4:4 + o[2]]


def preset(name, look, used=1, look2=(255, 0, 0, 16, 100, 71), scene=0xFF):
    return bytes([used]) + name.encode()[:15].ljust(15, b"\0") + bytes(look) + bytes(look2 if used else [0] * 6) + \
        bytes([scene if used else 0])


LOOK_IDX = [1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 22, 23, 24]


def look_of(r):
    return [r[i] for i in LOOK_IDX]


def pstats():
    s = (ctypes.c_int * 3)()
    lib.sim_pre_stats(s)
    return dict(violations=s[0], erases=s[1], source=s[2])


def test_presets_store_load_and_step():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    assert pstats()["source"] == 0 and lib.sim_pre_step(-1, 1) == -1, "no presets yet"
    assert pre(0x28, [0]) == bytes([0, 0]) + bytes(41)
    blue = rgb(effect=WAVE, hue=170, sat=255, bright=200, speed=4, zones=((4, 85, 255), (0, 0, 0), (3, 0, 0)), wb=(0, 10, 40))
    assert pre(0x29, [2] + list(preset("Blue wave", look_of(blue)))) == bytes([0, 2])
    assert pre(0x29, [5] + list(preset("Red", look_of(rgb(hue=0, sat=255))))) == bytes([0, 5])
    assert pre(0x28, [2])[2:] == preset("Blue wave", look_of(blue))
    lib.sim_pre_init()                                      # power cycle
    assert pstats()["source"] in (1, 2) and pre(0x28, [5])[2:] == preset("Red", look_of(rgb(hue=0, sat=255)))
    cur = bytearray(rgb(on=0, power=2, where={84: 3}))      # cap and LED places stay the keyboard's
    assert lib.sim_pre_apply(2, ctypes.create_string_buffer(full(cur), RS + 64)) == 1
    b = ctypes.create_string_buffer(full(cur), RS + 64)
    lib.sim_pre_apply(2, b)
    got = b.raw[:RS]
    assert b.raw[RS + 1:RS + 7] == bytes((255, 0, 0, 16, 100, 71)), "look2 too"
    assert look_of(got) == look_of(blue) and got[7] == 2 and got[17:22] == cur[17:22]
    assert lib.sim_pre_apply(3, b) == 0, "empty slot"
    assert [lib.sim_pre_step(-1, 1), lib.sim_pre_step(2, 1), lib.sim_pre_step(5, 1)] == [2, 5, 2]
    assert [lib.sim_pre_step(-1, -1), lib.sim_pre_step(2, -1)] == [5, 5]
    assert pre(0x29, [2] + list(preset("", [0] * 18, used=0))) == bytes([0, 2]), "delete"
    assert pre(0x28, [2])[2:] == bytes(41) and lib.sim_pre_step(-1, 1) == 5
    assert pstats()["violations"] == 0


def test_presets_ab_and_bad_input():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    good = preset("A", look_of(rgb()))
    for k in range(4):
        assert pre(0x29, [0] + list(good))[0] == 0
    f = ctypes.create_string_buffer(0x2000); lib.sim_pre_flash(f); f = f.raw
    seqs = [int.from_bytes(f[o + 8:o + 12], "little") for o in (0, 0x1000)]
    assert sorted(seqs) == [3, 4] and pstats()["erases"] == 4, "saves alternate between the two sectors"
    bad = bytearray(good); bad[1 + 15 + 1] = 9           # effect 9
    assert pre(0x29, [1] + list(bad)) == bytes([3, 1])
    assert pre(0x29, [8] + list(good)) == bytes([1, 8]) and pre(0x28, [8])[0] == 1, "slots 0-7"
    assert pre(0x29, [0, 1, 2]) [0] == 1, "short write"
    used2 = bytearray(good); used2[0] = 2
    assert pre(0x29, [1] + list(used2))[0] == 3
    assert pstats()["erases"] == 4 and pstats()["violations"] == 0, "nothing written for refused presets"
    C.fresh()
    assert C.stats()["violations"] == 0


def test_layout_generated_up_to_date():
    import subprocess
    r = subprocess.run([sys.executable, os.path.join(HERE, "gen_rgb_layout.py"), "--check"])
    assert r.returncode == 0, "run python firmware/host/gen_rgb_layout.py"



# ---------------------------------------------------------------------------- second block: range, background, distance, fade
def hue_set(px, leds):
    return {px_of(px, i) for i in leds}


def test_colour_range_wave_and_spiral():
    for fx in (WAVE, SPIRAL):
        base = rgb(effect=fx, hue=170, sat=255, bright=255)
        one = render(base + rgb2(base, range=0), 500)
        assert len(hue_set(one, range(84))) == 1 and px_of(one, 0) == hsv(170, 255, 255), "range 0: the hue only"
        band = render(base + rgb2(base, range=40), 500)
        cols = hue_set(band, range(84))
        assert 3 < len(cols) and all(c[1] < 140 for c in cols), "a narrow band round blue: no greens"
        full_ = render(base + rgb2(base, range=255), 500)
        assert len(hue_set(full_, range(84))) > len(cols), "the whole wheel"
        a = [render(base + rgb2(base, range=40), t) for t in range(0, 8000, 50)]
        for x, y in zip(a, a[1:]):                       # a band sways there and back: no jump between frames
            assert all(abs(int(p) - int(q)) < 60 for p, q in zip(x, y))


def test_background_colour_for_reactive_and_ripple():
    for fx in (REACTIVE, RIPPLE):
        base = rgb(effect=fx, hue=0, sat=255, bright=255)
        r = base + rgb2(base, bg_hue=170, bg_sat=255, bg_bright=128)
        render(r, 0)
        idle = px_of(render(r, 10), 0)
        assert idle == hsv(170, 255, 64) and idle == px_of(render(r, 10), 50), "a blue resting board"
        lib.sim_rgb_press(ESC, 20)
        hit = px_of(render(r, 20), 0)
        assert hit[0] > 240 and hit[2] < 10, "the key flashes red"
        dark = base + rgb2(base, bg_bright=0)
        render(dark, 3000)
        assert px_of(render(dark, 3010), 5) == (0, 0, 0), "background off"


def test_ripple_distance():
    base = rgb(effect=RIPPLE, hue=85, sat=255, bright=255)
    short = base + rgb2(base, dist=20, bg_bright=0, fade=0)
    render(short, 0)
    lib.sim_rgb_press(ESC, 100)
    far = 12                                              # F12, 56 quarter keys from Esc
    seen = max(px_of(render(short, t), far)[1] for t in range(100, 4000, 20))
    assert seen == 0, "a short ripple never gets to F12"
    long = base + rgb2(base, dist=200, bg_bright=0, fade=0)
    render(long, 5000)
    lib.sim_rgb_press(ESC, 5100)
    seen = max(px_of(render(long, t), far)[1] for t in range(5100, 9000, 20))
    assert seen > 100, "a long one does"


def test_fade():
    base = rgb(effect=REACTIVE, hue=0, sat=255, bright=255)
    quick, slow = base + rgb2(base, fade=0, bg_bright=0), base + rgb2(base, fade=255, bg_bright=0)
    render(quick, 0); lib.sim_rgb_press(ESC, 10)
    assert px_of(render(quick, 200), 0) == (0, 0, 0), "fade 0: gone in 150 ms"
    render(slow, 1000); lib.sim_rgb_press(ESC, 1010)
    assert px_of(render(slow, 3000), 0)[0] > 50, "fade 255: still glowing after 2 s"


def test_stars_colour_range():
    base = rgb(effect=STARS, hue=40, sat=255, bright=255)
    def star_cols(r):
        cols = set()
        render(r, 0)
        for t in range(20, 3000, 20):
            px = render(r, t)
            cols |= {c for c in leds(px)[:103] if max(c) == 255}
        return cols
    one = star_cols(base + rgb2(base, range=0, bg_bright=0))
    many = star_cols(base + rgb2(base, range=255, bg_bright=0))
    assert one == {hsv(40, 255, 255)}, one
    assert len(many) > 5, "random colours"


def test_second_block_checked():
    d = rgb2(defaults())
    assert lib.sim_rgb2_check(d) == -1
    for i, v in [(0, 2), (5, 7), (9, 6), (10, 2), (20, 1)]:   # 8-16 per-zone extras, 17+ reserved
        b = bytearray(d); b[i] = v
        assert lib.sim_rgb2_check(bytes(b)) == i
    C.fresh()
    s = bytearray(C.settings()); s[1029] = 3                # distance under 8
    st, seq, bad = C.apply(bytes(s))
    assert (st, bad) == (3, 1024 + 5)


def test_presets_version_1_still_load():
    import zlib, struct
    lib.sim_pre_wipe()
    look = [1, WAVE, 200, 255, 180, 3] + [0] * 12
    slot = bytes([1]) + b"Old".ljust(15, b"\0") + bytes(look)
    body = slot + bytes(34) * 7
    rec = struct.pack("<IHHII", 0x5038374D, 1, 272, 5, zlib.crc32(body)) + body
    f = bytearray(b"\xff" * 0x2000); f[:len(rec)] = rec
    lib.sim_pre_set(bytes(f))
    lib.sim_pre_init()
    assert pstats()["source"] == 1
    got = pre(0x28, [0])[2:]
    assert got[:34] == slot, "name and look as stored"
    r = rgb(effect=WAVE, hue=200, sat=255, bright=180, speed=3)
    assert got[34:40] == rgb2(r)[1:7], "look2 from the preset's own look"
    assert got[40] == 0xFF, "no scene stored"
    assert pre(0x28, [1])[2:] == bytes(41)
    assert pre(0x29, [3] + list(preset("New", look_of(rgb()))))[0] == 0   # the next save: version 4
    f2 = ctypes.create_string_buffer(0x2000); lib.sim_pre_flash(f2)
    assert struct.unpack_from("<HH", f2.raw, 0x1000 + 4) == (5, 1224) and f2.raw[:len(rec)] == bytes(rec)



# ---------------------------------------------------------------------------- custom scenes (effect 7)
import zlib
CUSTOM, SCANNER, CHASE = 7, 7, 8


SC, LB = 224, 26                                                   # scene and layer bytes (protocol 18)


def layer(leds, effect=0, hue=0, sat=255, bright=255, speed=2, range_=255, bg=(0, 0, 0), dist=100, fade=71, flags=0, phase=0):
    m = bytearray(13)
    for i in leds:
        m[i >> 3] |= 1 << (i & 7)
    return bytes(m) + bytes([effect, hue, sat, bright, speed, range_, bg[0], bg[1], bg[2], dist, fade, flags, phase])


def scene(layers, name="Test"):
    b = name.encode()[:15].ljust(15, b"\0") + bytes([len(layers)]) + b"".join(layers)
    return b + bytes(SC - len(b))


def scene_v4(layers, name="Test"):                                  # a 216-byte scene of version 4 records
    b = name.encode()[:15].ljust(15, b"\0") + bytes([len(layers)]) + b"".join(L[:25] for L in layers)
    return b + bytes(216 - len(b))


def scene_put(k, data, save=1):
    for off in range(0, SC, 56):
        n = min(56, SC - off)
        assert pre(0x2B, [k, off, n] + list(data[off:off + n]))[0] == 0
    return pre(0x2C, [k] + list(zlib.crc32(data).to_bytes(4, "little")) + [save])


def scene_get(k):
    out = b""
    for off in range(0, SC, 56):
        n = min(56, SC - off)
        r = pre(0x2A, [k, off, n])
        assert r[0] == 0 and r[3] == n
        out += r[4:4 + n]
    return out


def custom(k=0, bright=255):
    base = rgb(effect=CUSTOM, bright=bright)
    return base + rgb2(base)[:7] + bytes([k]) + bytes(56)


def lit(px):
    return [i for i in range(N) if px_of(px, i) != (0, 0, 0)]


ALL = range(104)
LEFT = list(range(96, 103))


def test_scene_store_and_protocol():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    assert scene_get(0) == bytes(SC), "no scenes yet"
    sc = scene([layer(ALL, hue=0), layer([0], hue=170)], "Esc blue")
    assert scene_put(1, sc) == bytes([0, 1, 0xFF])
    assert scene_get(1) == sc
    lib.sim_pre_init()
    assert scene_get(1) == sc, "saved"
    bad = bytearray(sc); bad[16 + LB + 13] = 11                # layer 1 effect 11 (9 = heatmap, 10 = wpm)
    assert scene_put(2, bytes(bad)) == bytes([3, 2, 16 + LB + 13])
    assert scene_get(2) == bytes(SC), "refused: nothing changed"
    data = scene([layer(ALL)])
    for off in range(0, SC, 56):
        pre(0x2B, [3, off, min(56, SC - off)] + list(data[off:off + 56]))
    assert pre(0x2C, [3, 1, 2, 3, 4, 1])[0] == 2, "CRC mismatch"
    assert pre(0x2B, [4, 0, 8] + [0] * 8)[0] == 1 and pre(0x2A, [0, 210, 20])[0] == 1, "scene 0-3, 224 bytes"
    e0 = pstats()["erases"]
    assert scene_put(0, scene([layer(ALL, hue=85)]), save=0)[0] == 0
    assert pstats()["erases"] == e0 and scene_get(0) != bytes(SC), "live, not saved"
    lib.sim_pre_init()
    assert scene_get(0) == bytes(SC), "gone after a power cycle"
    assert pstats()["violations"] == 0



def test_presets_version_3_load_with_their_scenes():
    import struct
    lib.sim_pre_wipe()
    look = [1, WAVE, 200, 255, 180, 3] + [0] * 12
    slots = [bytes([1]) + ("P%d" % k).encode().ljust(15, b"\0") + bytes(look) + bytes([255, 0, 0, 16, 100, 71 + k])
             if k in (0, 7) else bytes(40) for k in range(8)]
    sc = scene([layer(ALL, hue=0), layer([0], hue=170)], "Kept")
    body = b"".join(slots) + scene_v4([layer(ALL, hue=0), layer([0], hue=170)], "Kept") + bytes(216 * 2) + scene_v4([layer([5], hue=85)], "Last")
    rec = struct.pack("<IHHII", 0x5038374D, 3, 1184, 9, zlib.crc32(body)) + body
    f = bytearray(b"\xff" * 0x2000); f[0x1000:0x1000 + len(rec)] = rec
    lib.sim_pre_set(bytes(f))
    lib.sim_pre_init()
    assert pstats()["source"] == 2
    for k in range(8):
        assert pre(0x28, [k])[2:] == (slots[k] + b"\xff" if k in (0, 7) else bytes(41)), k
    assert scene_get(0) == sc and scene_get(3)[:4] == b"Last", "scenes moved with the longer slots"
    assert lib.sim_pre_step(-1, 1) == 0 and lib.sim_pre_step(0, 1) == 7
    assert pre(0x29, [2] + list(preset("New", look_of(rgb()), scene=1)))[0] == 0
    lib.sim_pre_init()
    assert scene_get(0) == sc and scene_get(3)[:4] == b"Last" and pre(0x28, [2])[2:][40] == 1, "saved as version 4"
    assert pstats()["violations"] == 0


def test_presets_keep_their_scene():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    look = look_of(rgb(effect=CUSTOM))
    assert pre(0x29, [0] + list(preset("Scene 3", look, scene=2)))[0] == 0
    assert pre(0x29, [1] + list(preset("Any", look)))[0] == 0                # 0xFF: the selected one stays
    assert pre(0x29, [2] + list(preset("Bad", look, scene=4))) == bytes([3, 2]), "scene 0-3 or 0xFF"
    old = preset("Old page", look)[:40]                                     # protocol 8 / 9 page: 40 bytes
    assert pre(0x29, [3] + list(old)) == bytes([0, 3]) and pre(0x28, [3])[2:] == old + b"\xff"
    assert pre(0x29, [4] + list(bytes(40))) == bytes([0, 4]) and pre(0x28, [4])[2:] == bytes(41), "old page deletes"
    assert pre(0x29, [5] + list(old[:39]))[0] == 1, "too short"
    cur = bytearray(rgb(effect=0))
    for slot, want in [(0, 2), (1, 3), (3, 3)]:
        r2 = bytearray(rgb2(cur)); r2[7] = 3
        b = ctypes.create_string_buffer(bytes(cur) + bytes(r2), RS + 64)
        assert lib.sim_pre_apply(slot, b) == 1
        assert b.raw[RS + 7] == want and b.raw[2] == CUSTOM, slot
    assert pstats()["violations"] == 0


def test_scene_layers_draw_bottom_to_top():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    scene_put(0, scene([layer(ALL, hue=0), layer([0, 1, 2], hue=170), layer([1], hue=85)]))
    px = render(custom(0), 0)
    assert px_of(px, 0) == hsv(170, 255, 255) and px_of(px, 1) == hsv(85, 255, 255) and px_of(px, 5) == (255, 0, 0)
    half = render(custom(0, bright=128), 0)
    assert px_of(half, 5) == px_of(render(rgb(bright=128, sat=255)), 5) == (64, 0, 0), "dimmed like a built-in colour"
    assert px_of(render(custom(2), 0), 5) == (255, 255, 255), "an empty scene: the plain colour"


def test_scene_scanner_bounces():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    scene_put(0, scene([layer(LEFT, effect=SCANNER, hue=0, fade=0, flags=2 << 1)]))   # top to bottom
    heads = []
    for t in range(0, 3000, 50):
        px = render(custom(0), t)
        best = max(LEFT, key=lambda i: px_of(px, i)[0])
        heads.append(best if px_of(px, best)[0] > 200 else None)
        assert all(i in LEFT for i in lit(px)), "only the left edge"
    seen = [h for h in heads if h is not None]
    assert 96 in seen and 102 in seen, "end to end"
    turn = seen.index(102)
    assert seen[0] == 96 and seen[:turn + 1] == sorted(seen[:turn + 1]), "down the edge"
    back = seen[turn:]
    assert back == sorted(back, reverse=True) and back[-1] == 96, "and back up"


def test_scene_chase_loops_round_its_leds():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    f = [1, 2, 3, 4]                                          # F1-F4, LEDs 1-4
    scene_put(0, scene([layer(f, effect=CHASE, hue=85, speed=2)]))
    order = []
    for t in range(0, 3000, 150):
        px = render(custom(0), t)
        order.append(max(f, key=lambda i: px_of(px, i)[1]))
        assert all(i in f for i in lit(px))
    steps = [b - a for a, b in zip(order, order[1:]) if b != a]
    assert order[0] == 1 and set(order) == set(f) and all(d in (1, -3) for d in steps), order   # 1,2,3,4,1,...


def test_scene_clear_background_shows_layers_below():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    alphas = list(range(31, 41))                              # Q-P row LEDs
    scene_put(0, scene([layer(ALL, hue=85, bright=128), layer(alphas, effect=REACTIVE, hue=0, flags=1)]))
    render(custom(0), 0)
    px = render(custom(0), 10)
    green = hsv(85, 255, 64)
    assert px_of(px, 31) == green and px_of(px, 60) == green, "idle: the green layer shows through"
    key = 31                                                  # Q
    lib.sim_rgb_press(key, 20)
    px = render(custom(0), 20)
    red = [i for i in range(N) if px_of(px, i)[0] > 200]
    assert len(red) == 1 and red[0] in alphas, red            # the pressed key flashes
    assert all(px_of(px, i) == green for i in range(84) if i not in red)


def test_scene_stars_stay_in_their_mask():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    zone = list(range(84, 89))                                # the strip
    scene_put(0, scene([layer(zone, effect=STARS, hue=40, speed=4, bg=(0, 0, 0), range_=0)]))
    on = set()
    render(custom(0), 0)
    for t in range(20, 3000, 20):
        on |= set(lit(render(custom(0), t)))
    assert on and on <= set(zone), on


def test_rgb2_scene_index_checked():
    d = bytearray(rgb2(defaults()))
    d[7] = 3
    assert lib.sim_rgb2_check(bytes(d)) == -1
    d[7] = 4
    assert lib.sim_rgb2_check(bytes(d)) == 7


FIXED, FIXED_BG, RING, REVERSE = 0x08, 0x10, 0x20, 0x40


def test_scene_phase_shifts_the_cycle():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    per = 3000                                              # breathe, speed 2
    scene_put(0, scene([layer([0], effect=1, hue=0), layer([1], effect=1, hue=0, phase=128)]))
    for t in range(0, 6000, 250):
        px = render(custom(0), 10000 + t)
        later = render(custom(0), 10000 + t + per // 2)
        assert px_of(px, 1) == px_of(later, 0), t           # half a period ahead
    scene_put(0, scene([layer([0], effect=2, hue=0), layer([1], effect=2, hue=0, phase=64),
                        layer([2], effect=REACTIVE, hue=0, phase=200)]))
    w0 = [px_of(render(custom(0), 20000 + t), 1) for t in range(0, 4000, 500)]
    w1 = [px_of(render(custom(0), 20000 + t + 1000), 1) for t in range(0, 4000, 500)]
    assert w0 != [px_of(render(custom(0), 20000 + t), 0) for t in range(0, 4000, 500)] and w0 and w1, "wave shifted"
    assert pre(0x2A, [0, 16 + 2 * LB + 25, 1])[4] == 200, "reactive keeps the byte (no effect on it)"
    assert pre(0x2A, [0, 16 + LB + 25, 1])[4] == 64, "stored"


def test_scene_fixed_brightness_ignores_the_card():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    scene_put(0, scene([layer([0], hue=0, bright=128), layer([1], hue=0, bright=128, flags=FIXED),
                        layer([2], effect=REACTIVE, hue=0, bg=(85, 255, 200), flags=FIXED_BG),
                        layer([3], effect=REACTIVE, hue=0, bg=(85, 255, 200))]))
    full, half = render(custom(0), 0), render(custom(0, bright=128), 0)
    assert px_of(full, 0) == px_of(full, 1) == hsv(0, 255, 128 * 128 // 255)
    assert px_of(half, 1) == px_of(full, 1) and px_of(half, 0) == hsv(0, 255, 64 * 64 // 255), "scaled unless fixed"
    assert px_of(half, 2) == px_of(full, 2) == hsv(85, 255, 200 * 200 // 255)
    assert px_of(half, 3) == hsv(85, 255, 100 * 100 // 255)


def test_scene_ring_chase_as_the_zones():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    scene_put(0, scene([layer(range(89, 96), effect=CHASE, hue=0, flags=RING)]))
    seen = set()
    for t in range(0, 3000, 20):
        seen |= set(lit(render(custom(0), t)))
    assert seen and seen <= set(range(89, 96)), "only its own LEDs light, round the whole ring"
    dark = sum(1 for t in range(0, 3000, 20) if not lit(render(custom(0), t)))
    assert dark > 30, "the head spends most of the loop on the rest of the ring"
    scene_put(0, scene([layer(range(84, 104), effect=CHASE, hue=0, flags=RING | REVERSE, phase=0)]))
    assert scene_get(0)[16 + 24] == RING | REVERSE
    assert scene_put(1, scene([layer([0], flags=0x80)]))[0] == 3, "unknown flag"


HEAT = 9


def test_scene_heatmap_colours_keys_by_presses():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    hot, cold = hsv(0, 255, 255), hsv(170, 255, 100 * 100 // 255)
    scene_put(0, scene([layer(range(104), effect=HEAT, hue=0, sat=255, bg=(170, 255, 100), speed=4)]))   # 15 s half-life
    t = 50000
    render(custom(0), t)
    for _ in range(4):
        lib.sim_rgb_press(16, t)                              # one key 4 times, another once
    lib.sim_rgb_press(17, t)
    px = render(custom(0), t)
    counts = {}
    for i in range(84):
        counts[px_of(px, i)] = counts.get(px_of(px, i), 0) + 1
    assert counts.get(cold, 0) == 84 - 2, "never pressed: the background colour"
    a, b = [i for i in range(84) if px_of(px, i) != cold]
    one, four = sorted([a, b], key=lambda i: px_of(px, i) == hot)
    assert px_of(px, four) == hot and px_of(px, one) not in (hot, cold), "most pressed = the colour, between = in between"
    assert all(px_of(px, i) == (0, 0, 0) or px_of(px, i) == cold for i in range(84, 104)), "edges: never pressed"
    t += 60000                                               # 4 half-lives: 4 presses fade to 0.25 ...
    lib.sim_rgb_press(17, t)                                 # ... and the other key gets one more (1 + 1/16)
    px = render(custom(0), t)
    assert px_of(px, one) == hot and px_of(px, four) not in (hot, cold), "older presses fade"


WPM = 10
STRIP = list(range(84, 89))


def test_scene_wpm_meter():
    lib.sim_pre_wipe(); lib.sim_pre_init()
    on, off = hsv(85, 255, 255), hsv(170, 255, 100 * 100 // 255)
    # left edge: a bar from the bottom (reverse), full at 60 WPM, 3 s; no hue run (range 0)
    scene_put(0, scene([layer(LEFT, effect=WPM, hue=85, range_=0, bg=(170, 255, 100), dist=60, flags=0x40)]))
    t = 70000
    px = render(custom(0), t)
    assert all(px_of(px, i) == off for i in LEFT), "idle: all background"
    for _ in range(15):                                      # 15 presses in the bucket of 3 s = 60 WPM
        lib.sim_rgb_press(16, t)
    px = render(custom(0), t)
    assert all(px_of(px, i) == on for i in LEFT), "full scale: all lit"
    t += 3000                                                # one time constant: 37 % = 2.6 of 7 LEDs, from the bottom
    px = render(custom(0), t)
    assert [px_of(px, i) == on for i in LEFT] == [False] * 5 + [True] * 2, "the bottom two lit"
    assert px_of(px, 100) not in (on, off), "the edge of the bar part lit"
    t += 60000
    px = render(custom(0), t)
    assert all(px_of(px, i) == off for i in LEFT), "a minute idle: empty"
    # the hue runs down along the bar: green (85) to red (85 - 85)
    scene_put(0, scene([layer(LEFT, effect=WPM, hue=85, range_=85, dist=60, flags=0x40)]))
    for _ in range(30):
        lib.sim_rgb_press(16, t)
    px = render(custom(0), t)
    assert px_of(px, 102) == hsv(85, 255, 255) and px_of(px, 96) == hsv(0, 255, 255), "green at the bottom, red at the top"
    # the strip from the middle out: at 1/5 only the middle LED
    t += 60000
    scene_put(0, scene([layer(STRIP, effect=WPM, hue=0, range_=0, dist=60, flags=0x20)]))
    for _ in range(3):                                       # 12 WPM of 60
        lib.sim_rgb_press(16, t)
    px = render(custom(0), t)
    assert [px_of(px, i) != (0, 0, 0) for i in STRIP] == [False, False, True, False, False], "the middle first"
    for _ in range(6):                                       # 36 WPM: the middle and its neighbours
        lib.sim_rgb_press(16, t)
    px = render(custom(0), t)
    assert [px_of(px, i) == hsv(0, 255, 255) for i in STRIP] == [False, True, True, True, False], "then outwards"
    assert px_of(px, 84) == px_of(px, 88) == (0, 0, 0), "the ends not yet"
    for _ in range(3):                                       # 48 WPM: the ends half lit, both together
        lib.sim_rgb_press(16, t)
    px = render(custom(0), t)
    assert px_of(px, 84) == px_of(px, 88) not in ((0, 0, 0), hsv(0, 255, 255)), "both ends together"
    # glow: one colour from the background (idle) to the colour (full)
    t += 60000
    scene_put(0, scene([layer(STRIP, effect=WPM, hue=0, bg=(170, 255, 100), dist=60, flags=0x80)]))
    px = render(custom(0), t)
    assert all(px_of(px, i) == off for i in STRIP), "idle: the background"
    for _ in range(15):
        lib.sim_rgb_press(16, t)
    px = render(custom(0), t)
    assert all(px_of(px, i) == hsv(0, 255, 255) for i in STRIP), "full: the colour"
    assert scene_put(1, scene([layer(STRIP, effect=0, flags=0x80)]))[0] == 3, "glow only on wpm"


def with_intro(r, kind, length=0, flags=0):
    b = bytearray(full(r))
    b[RS + 17], b[RS + 18], b[RS + 19] = kind, length, flags
    return bytes(b)


def frame(rr, ms):
    b = ctypes.create_string_buffer(N * 3)
    lib.sim_rgb_frame(rr, ms, b)
    return b.raw


def test_startup_intros():
    red = rgb(hue=0, sat=255)
    normal = render(red, 0)
    lit_ = lambda px: {i for i in range(84) if px_of(px, i) != (0, 0, 0)}   # keys lit
    # wipe: dark ahead of the band, the lighting behind it, then the lighting alone
    rr = with_intro(red, 5)
    lib.sim_rgb_intro_start(1000, 2000)                      # main part 1500 ms, fade 500 ms
    assert lib.sim_rgb_intro_playing()
    a = lit_(frame(rr, 1000))
    b = lit_(frame(rr, 1750))
    assert len(a) < 10 and 30 < len(b) < 70, (len(a), len(b))
    x = [px_of(frame(rr, 1750), i) != (0, 0, 0) for i in (0, 12)]   # Esc lit, the far right key not yet
    assert x == [True, False], x
    assert frame(rr, 3000) == normal and not lib.sim_rgb_intro_playing(), "over: the lighting"
    # ripple: from Space (LED 76) out; Esc (LED 0) last
    rr = with_intro(red, 6)
    lib.sim_rgb_intro_start(0, 2000)
    px = frame(rr, 100)
    assert px_of(px, 76) != (0, 0, 0) and px_of(px, 0) == (0, 0, 0)
    assert px_of(frame(rr, 1499), 0) != (0, 0, 0), "it reaches Esc by the end"
    # chase in: the ring first, the keys dark; then the keys fade in
    rr = with_intro(red, 8)
    lib.sim_rgb_intro_start(0, 2000)
    px = frame(rr, 375)                                      # a quarter of 1500: half the ring
    ring = [i for i in range(84, 103) if px_of(px, i) != (0, 0, 0)]
    assert 5 <= len(ring) <= 14 and not lit_(px), (ring, lit_(px))
    assert frame(rr, 2000) == normal
    # a scene from its start, its last frame faded into the lighting
    lib.sim_pre_wipe(); lib.sim_pre_init()
    scene_put(0, scene([layer(range(104), hue=85, sat=255)]))
    rr = with_intro(red, 1)
    lib.sim_rgb_intro_start(0, 2000)
    green = px_of(frame(rr, 100), 30)
    assert green == hsv(85, 255, 255), green
    mid = px_of(frame(rr, 1750), 30)
    assert mid not in (green, px_of(normal, 30)) and mid[0] and mid[1], mid
    assert frame(rr, 2001) == normal
    # lighting off: nothing, and no intro
    lib.sim_rgb_intro_start(0, 2000)
    assert frame(with_intro(rgb(on=0, hue=0, sat=255), 5), 10) == bytes(N * 3)
    # no intro set: the lighting from the start
    lib.sim_rgb_intro_start(0, 2000)
    assert frame(with_intro(red, 0), 10) == normal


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
