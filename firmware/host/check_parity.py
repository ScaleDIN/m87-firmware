"""Parity cases for the settings page's copy of the status-page renderer (webui/ui/screen.js) against the C one.

    python firmware/host/check_parity.py [n]      writes webui/parity.json (git-ignored): n random layouts + models,
                                                  each with the frame lcd_status.c draws (status_sim.dll)

Then open the built page (python -m http.server --directory webui) and run in its console:
    await M87parity()        -> {cases, failed: [...]}   (defined in device.js; compares screen.js pixel for pixel)
"""
import base64
import ctypes
import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import preview_status as PS  # noqa: E402

lib = PS.lib
lib.status_check_screen.restype = ctypes.c_int


def random_widget(rnd):
    t = rnd.randrange(1, 15)
    w = rnd.randint(1, 12)
    h = rnd.randint(1, 6)
    x = rnd.randint(0, 12 - w)
    y = rnd.randint(0, 6 - h)
    color = rnd.randrange(8) | rnd.randrange(5) << 4      # 5 font families (4 = Nixie)
    opt, arg = 0, 0
    if t == 1:
        opt, arg = rnd.randrange(4), rnd.randrange(8)
    elif t == 2:
        opt = rnd.randrange(5)
    elif t == 3:
        opt = rnd.randrange(2)
    elif t == 4:
        opt = rnd.randrange(1, 8)
    elif t == 8:
        opt, arg = rnd.randrange(3), rnd.randrange(4)
    elif t in (11, 13, 14):
        opt = rnd.randrange(2)
    return bytes([t, x, y, w, h, opt, color, arg])


def random_case(rnd, i):
    s = PS.default_screen()
    if i:                                                    # case 0: the default page as it is
        s[1] = rnd.randint(1, 4)
        s[2] = rnd.randrange(10)                             # screen brightness: both checks must accept 0-9
        for c in range(8):
            s[4 + 3 * c:7 + 3 * c] = bytes(rnd.randrange(256) for _ in range(3))
        for p in range(4):
            ws = [random_widget(rnd) for _ in range(rnd.randint(0, 12))]
            block = bytearray(96)
            for k, w in enumerate(ws):
                block[k * 8:k * 8 + 8] = w
            s[28 + 96 * p:28 + 96 * (p + 1)] = block
        chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,-/:%"
        for t in range(4):
            txt = "".join(rnd.choice(chars) for _ in range(rnd.randint(0, 16))).encode()
            s[412 + 16 * t:428 + 16 * t] = txt + bytes(16 - len(txt))
    assert lib.status_check_screen(bytes(s)) == -1, i
    m = dict(time_ok=int(rnd.random() < 0.85), hour=rnd.randrange(24), min=rnd.randrange(60), sec=rnd.randrange(60),
             wday=rnd.randrange(7), day=rnd.randint(1, 28), month=rnd.randint(1, 12), year=rnd.randrange(100),
             leds=rnd.randrange(8), wpm=rnd.choice([0, 7, 62, 140, 1500]), keys=rnd.choice([0, 9, 1234, 987654321]),
             link=rnd.randrange(5), link_st=rnd.randrange(4), blink=rnd.randrange(2), mac=rnd.randrange(2),
             bat=rnd.choice([255, 0, 5, 19, 20, 21, 64, 99, 100]),
             rssi=rnd.choice([0, -1, -45, -60, -61, -70, -71, -80, -81, -90, -91, -99, -100, -127]))
    hist = [rnd.randrange(256) if rnd.random() < 0.7 else 0 for _ in range(30)]
    page = rnd.randrange(5)
    frame = PS.frame(s, page, hist=hist, **m)
    m["keys_today"] = m.pop("keys")
    m["hist"] = hist
    return {"screen": base64.b64encode(bytes(s)).decode(), "model": m, "page": page,
            "frame": base64.b64encode(frame).decode()}


if __name__ == "__main__":
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 60
    rnd = random.Random(870)
    cases = [random_case(rnd, i) for i in range(n)]
    out = os.path.join(ROOT, "webui", "parity.json")
    with open(out, "w") as f:
        json.dump(cases, f)
    print(f"wrote {out}: {n} cases")
