"""Host tests for firmware/src/rtc.c: the PCF8563 / BM8563 driver against a wire-level chip model (kb_sim.c), time
keeping between reads, the calendar, and the USB commands 0x26 TIME_GET / 0x27 TIME_SET.

    firmware/host/build_sim.sh      then:  python firmware/host/test_rtc.py
"""
import ctypes
import datetime
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_kb as T  # noqa: E402  (same DLL)

lib = T.lib
U8 = ctypes.c_char_p
for fn, args, res in [("sim_rtc_setup", [ctypes.c_int, U8], None), ("sim_rtc_regs", [U8], None),
                      ("sim_rtc_init", [ctypes.c_uint32], None), ("sim_rtc_poll", [ctypes.c_uint32, ctypes.c_int], None),
                      ("sim_rtc_now", [ctypes.c_uint32, U8], ctypes.c_int),
                      ("sim_rtc_report", [U8, ctypes.c_int, ctypes.c_uint32], ctypes.c_int),
                      ("sim_rtc_bus", [ctypes.POINTER(ctypes.c_uint32)], None),
                      ("sim_rtc_add", [U8, ctypes.c_uint32, U8, ctypes.POINTER(ctypes.c_uint32)], None),
                      ("sim_cfg_pop", [U8], ctypes.c_int)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res


def bcd(v):
    return (v // 10) << 4 | v % 10


def regs(sec=38, mn=7, hour=14, day=27, wday=5, month=11, year=26, vl=0):
    r = bytearray(16)
    r[2:9] = bytes([bcd(sec) | (0x80 if vl else 0), bcd(mn), bcd(hour), bcd(day), wday, bcd(month), bcd(year)])
    r[0], r[1] = 0x08, 0x00                     # control 1 with a test bit set: a set clears it to 0 (as stock)
    return bytes(r)


def chip(present=1, r=None):
    lib.sim_rtc_setup(present, r or regs())


def now(ms):
    out = ctypes.create_string_buffer(7)
    ok = lib.sim_rtc_now(ms, out)
    return ok, tuple(out.raw)


def bus():
    b = (ctypes.c_uint32 * 3)()
    lib.sim_rtc_bus(b)
    return tuple(b)


def drain():
    out = ctypes.create_string_buffer(64)
    while lib.sim_cfg_pop(out):
        pass


def cmd(c, payload=b"", t=0):
    drain()
    rep = bytes([5, c, len(payload), 0]) + payload
    rep += bytes(64 - len(rep))
    assert lib.sim_rtc_report(rep, 64, t) == 1
    out = ctypes.create_string_buffer(64)
    assert lib.sim_cfg_pop(out) == 1, "no reply"
    r = out.raw
    assert r[0] == 5 and r[1] == c
    return r[4:4 + r[2]]


# ---------------------------------------------------------------------------- tests
def test_read_bcd_and_bus_clean():
    chip()
    lib.sim_rtc_init(1000)
    assert now(1000) == (1, (38, 7, 14, 27, 5, 11, 26))
    us, starts, glitch = bus()
    assert starts == 2 and glitch == 0            # START + repeated START, nothing odd while SCL high
    assert us < 2000, us                          # one read keeps the CPU < 2 ms (at the modelled delays)


def test_time_runs_from_the_system_timer():
    chip()
    lib.sim_rtc_init(5000)
    assert now(5000 + 22 * 1000 + 999)[1][:3] == (0, 8, 14)        # 14:07:38 + 22.999 s
    assert now(5000 + 3600 * 1000)[1][:3] == (38, 7, 15)


def test_calendar_rollovers():
    def add(t, s):
        out = ctypes.create_string_buffer(7)
        d = ctypes.c_uint32()
        lib.sim_rtc_add(bytes(t), s, out, ctypes.byref(d))
        return tuple(out.raw), d.value
    base = datetime.datetime(2000, 1, 1)
    for start, secs in [((59, 59, 23, 31, 5, 12, 26), 1),          # new year
                        ((59, 59, 23, 28, 6, 2, 28), 1),           # 2028 is a leap year: Feb 29
                        ((59, 59, 23, 29, 2, 2, 28), 1),           # ... then March 1
                        ((59, 59, 23, 28, 0, 2, 27), 1),           # 2027 is not: March 1
                        ((0, 0, 0, 1, 2, 1, 24), 86400 * 400 + 3661)]:
        t, days = add(start, secs)
        py = datetime.datetime(2000 + start[6], start[5], start[3], start[2], start[1], start[0]) + \
            datetime.timedelta(seconds=secs)
        assert t == (py.second, py.minute, py.hour, py.day, (start[4] + (py - datetime.datetime(
            2000 + start[6], start[5], start[3])).days) % 7, py.month, py.year - 2000), (start, t)
        assert days == (py - base).days, (start, days)
        assert t[4] == (py.weekday() + 1) % 7 or start[4] != (datetime.date(2000 + start[6], start[5], start[3]).weekday() + 1) % 7


def test_lost_time_and_no_chip():
    chip(r=regs(vl=1))                            # VL: the chip lost power since it was set
    lib.sim_rtc_init(0)
    assert now(0)[0] == 0
    assert cmd(0x26)[0] == 2                      # not set
    chip(r=regs(month=13))                        # nonsense counts as not set too
    lib.sim_rtc_init(0)
    assert now(0)[0] == 0
    chip(present=0)
    lib.sim_rtc_init(0)
    assert now(0)[0] == 0
    assert cmd(0x26)[0] == 1                      # no chip answers
    assert cmd(0x27, bytes([0, 0, 12, 1, 3, 1, 26]))[0] == 1


def test_set_then_get():
    chip(r=regs(vl=1))
    lib.sim_rtc_init(0)
    assert cmd(0x27, bytes([5, 30, 9, 3, 2, 2, 27]), 1000)[0] == 0
    r = ctypes.create_string_buffer(16)
    lib.sim_rtc_regs(r)
    assert r.raw[2:9] == bytes([0x05, 0x30, 0x09, 0x03, 0x02, 0x02, 0x27]) and r.raw[0] == 0   # VL clear, running
    assert r.raw[9:16] == bytes(7), "touched registers past the time"
    g = cmd(0x26, b"", 4000)
    assert g[0] == 0 and tuple(g[1:8]) == (8, 30, 9, 3, 2, 2, 27)
    assert now(4000) == (1, (8, 30, 9, 3, 2, 2, 27))


def test_set_refuses_bad_values():
    chip()
    lib.sim_rtc_init(0)
    before = ctypes.create_string_buffer(16)
    lib.sim_rtc_regs(before)
    for bad in ([60, 0, 0, 1, 0, 1, 26], [0, 60, 0, 1, 0, 1, 26], [0, 0, 24, 1, 0, 1, 26], [0, 0, 0, 0, 0, 1, 26],
                [0, 0, 0, 30, 0, 2, 26], [0, 0, 0, 29, 0, 2, 27], [0, 0, 0, 31, 0, 4, 26], [0, 0, 0, 1, 7, 1, 26],
                [0, 0, 0, 1, 0, 13, 26], [0, 0, 0, 1, 0, 1, 100]):
        assert cmd(0x27, bytes(bad))[0] == 3, bad
    after = ctypes.create_string_buffer(16)
    lib.sim_rtc_regs(after)
    assert after.raw == before.raw
    assert cmd(0x27, bytes([0, 0, 0, 29, 2, 2, 28]))[0] == 0          # Feb 29 2028 is fine
    assert cmd(0x27, bytes([1, 2]))[0] == 3                           # too short


def test_hourly_resync_only_when_idle():
    chip()
    lib.sim_rtc_init(0)
    s0 = bus()[1]
    lib.sim_rtc_poll(3600 * 1000 - 1, 1)
    assert bus()[1] == s0
    lib.sim_rtc_poll(3600 * 1000, 0)              # a key is held: wait
    assert bus()[1] == s0
    chip(r=regs(sec=0, mn=0, hour=16))            # the chip says 16:00:00 now
    lib.sim_rtc_poll(3600 * 1000 + 50, 1)
    assert bus()[1] == 2
    assert now(3600 * 1000 + 50)[1][:3] == (0, 0, 16)


def test_other_commands_not_handled():
    chip()
    lib.sim_rtc_init(0)
    for c in (0x01, 0x20, 0x25, 0x28, 0x30):
        rep = bytes([5, c, 0, 0]) + bytes(60)
        assert lib.sim_rtc_report(rep, 64, 0) == 0, hex(c)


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
