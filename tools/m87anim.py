#!/usr/bin/env python3
"""
m87anim - install screen animations on the M87 running our firmware (settings protocol 11, firmware/src/lcd_anim.h).

The same steps as the settings page's Animations card: each GIF is thinned out evenly to the frames it may use
(keeping its length), scaled to 240x135 (fill or fit), dithered to RGB565, then every frame goes into its own 64 KB
block from 0x3B0000 (erase, write, CRC read-back), and a small header with the counts and speeds goes last.
Nothing below 0x3B0000 can be written (the firmware refuses it twice).

  python tools/m87anim.py preview a.gif [b.gif] [--n1 34 --n2 35] [--fit fill|fit] -o sheet.png   # no keyboard
  python tools/m87anim.py install a.gif [b.gif] [--n1 34 --n2 35] [--fit fill|fit]
  python tools/m87anim.py boot icon.gif [--n 50] [--fit fit]   # the boot animation (50 frames at most, own space)
  python tools/m87anim.py factory backups/external_1.bin [--boot]   # the factory animations (or boot animation) back

Requires Pillow and hidapi (pip install pillow hidapi).
"""
from __future__ import annotations

import argparse
import os
import struct
import sys
import time
import zlib

from PIL import Image, ImageSequence

W, H = 240, 135
FRAME = W * H * 2
BLOCK = 0x10000
BASE = 0x3B
MAX = 69
BOOT_BASE = 0x09
BOOT_MAX = 50
BAYER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5]


# ---------------------------------------------------------------------------- converting
def load(path):
    """-> (frames as RGB images, start ms of each, total ms)"""
    im = Image.open(path)
    frames, start, t = [], [], 0
    for fr in ImageSequence.Iterator(im):
        frames.append(fr.convert("RGB"))
        start.append(t)
        d = fr.info.get("duration", 100) or 100
        t += max(20, d)
    return frames, start, t


def pick(src, n):
    frames, start, total = src
    out = []
    for i in range(n):
        ms, k = i * total / n, 0
        while k + 1 < len(frames) and start[k + 1] <= ms:
            k += 1
        out.append(frames[k])
    return out


def to_screen(img, fit):
    k = (min if fit == "fit" else max)(W / img.width, H / img.height)
    w, h = max(1, round(img.width * k)), max(1, round(img.height * k))
    canvas = Image.new("RGB", (W, H))
    canvas.paste(img.resize((w, h), Image.LANCZOS), ((W - w) // 2, (H - h) // 2))
    return canvas


def rgb565(img):
    """dithered (4x4 ordered, as the page) -> (64800 bytes big-endian, the image as the screen shows it)"""
    px = img.load()
    raw = bytearray(FRAME)
    shown = Image.new("RGB", (W, H))
    sp = shown.load()
    q = 0
    for y in range(H):
        for x in range(W):
            r, g, b = px[x, y]
            t = BAYER[(y & 3) * 4 + (x & 3)] / 16 - 0.5
            r5 = min(31, max(0, round((r + t * 8) / 255 * 31)))
            g6 = min(63, max(0, round((g + t * 4) / 255 * 63)))
            b5 = min(31, max(0, round((b + t * 8) / 255 * 31)))
            v = r5 << 11 | g6 << 5 | b5
            raw[q], raw[q + 1] = v >> 8, v & 255
            q += 2
            sp[x, y] = (r5 * 255 // 31, g6 * 255 // 63, b5 * 255 // 31)
    return bytes(raw), shown


def plan(paths, n1, n2, fit):
    """-> [(name, [raw frames], [shown images], delay ms)]"""
    srcs = [load(p) for p in paths]
    want = [len(s[0]) for s in srcs]
    ns = [n1, n2][:len(srcs)]
    for i in range(len(srcs)):
        if ns[i] is None:
            ns[i] = want[i]
    if sum(ns) > MAX:                      # share: thin the longer one first
        while sum(ns) > MAX:
            i = max(range(len(ns)), key=lambda k: ns[k])
            ns[i] -= 1
    out = []
    for p, s, n in zip(paths, srcs, ns):
        n = max(1, min(n, len(s[0])))
        conv = [rgb565(to_screen(f, fit)) for f in pick(s, n)]
        delay = min(2000, max(10, round(s[2] / n / 10) * 10))
        out.append((os.path.basename(p), [c[0] for c in conv], [c[1] for c in conv], delay))
    return out


# ---------------------------------------------------------------------------- the keyboard
class Kb:
    def __init__(self):
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "flasher"))
        import m87flash as F
        devs = F.find_interfaces()
        if not devs:
            sys.exit("keyboard not found (plugged in, USB mode?)")
        if not (devs[0].get("product_string") or "").startswith("M87 safe shell"):
            sys.exit("refusing: the keyboard doesn't run our firmware")
        self.d = F.Device(devs[0]["path"], 64)
        info = self.cmd(0x20)
        if info[0] < 11 or not info[1]:
            sys.exit(f"the keyboard's firmware has no animation support (settings protocol {info[0]}; needs 11)")

    def cmd(self, c, payload=b"", t=2.0):
        p = bytes(payload)
        rep = bytes([5, c, len(p), 0]) + p
        self.d.write(rep + b"\x00" * (64 - len(rep)))
        end = time.time() + t
        while time.time() < end:
            r = self.d.read(0.5)
            if r and r[0] == 5 and r[1] == c:
                return r[4:4 + r[2]]
        raise IOError(f"no reply to 0x{c:02X}")

    def send(self, c, payload=b""):
        p = bytes(payload)
        rep = bytes([5, c, len(p), 0]) + p
        self.d.write(rep + b"\x00" * (64 - len(rep)))

    def ok(self, c, payload=b"", what=""):
        end = time.time() + 20
        while True:
            r = self.cmd(c, payload)
            if r[0] == 0:
                return r
            if r[0] != 5 or time.time() > end:
                raise IOError(f"{what or hex(c)}: status {r[0]}")
            time.sleep(0.02 if c == 0x33 else 0.001)


def write(kb, frames, n1, n2, d1, d2, first=BASE, boot=False):
    t0 = time.time()
    kb.ok(0x32, bytes([len(frames)]) if len(frames) <= MAX else b"", what="begin")   # LCD: "ANIMATION k/n"
    try:
        for i, fr in enumerate(frames):
            blk = first + i
            a = blk * BLOCK
            for attempt in range(2):
                kb.ok(0x33, [blk], f"erase block {blk:X}")
                end = time.time() + 5                   # the erase runs on: streamed writes need it finished
                while kb.cmd(0x35)[1] and time.time() < end:
                    time.sleep(0.005)
                off = 0
                while off < len(fr):
                    n = min(56, 256 - ((a + off) & 255), len(fr) - off)
                    part = fr[off:off + n]
                    if part != b"\xff" * n:
                        body = (a + off).to_bytes(3, "little") + bytes([n]) + part
                        if attempt:
                            kb.ok(0x34, body, "write")          # second try: each write answered
                        else:
                            kb.send(0x38, body)                 # streamed; the CRC below checks it
                    off += n
                r = kb.ok(0x36, a.to_bytes(3, "little") + len(fr).to_bytes(3, "little"), "check")
                if struct.unpack_from("<I", r, 1)[0] == zlib.crc32(fr):
                    break
                if attempt:
                    raise IOError(f"frame {i + 1} doesn't read back right")
            el = time.time() - t0
            print(f"\r  frame {i + 1}/{len(frames)}  {el:5.0f} s  (~{el / (i + 1) * (len(frames) - i - 1):.0f} s left)  ",
                  end="", flush=True)
        print()
        return kb.ok(0x37, bytes([n1, n2]) + struct.pack("<HH", d1, d2) + (b"\x03" if boot else b"\x01"), "finish")
    except BaseException:
        try:
            kb.cmd(0x37, bytes([0, 0, 100, 0, 100, 0, 0]))
        except Exception:
            pass
        raise


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("preview", "install"):
        s = sub.add_parser(name)
        s.add_argument("gif", nargs="+")
        s.add_argument("--n1", type=int)
        s.add_argument("--n2", type=int)
        s.add_argument("--fit", choices=["fill", "fit"], default="fill")
        if name == "preview":
            s.add_argument("-o", required=True)
    b = sub.add_parser("boot")
    b.add_argument("gif")
    b.add_argument("--n", type=int)
    b.add_argument("--fit", choices=["fill", "fit"], default="fit")
    f = sub.add_parser("factory")
    f.add_argument("backup")
    f.add_argument("--boot", action="store_true", help="the original boot animation instead")
    a = ap.parse_args(argv)

    if a.cmd == "factory":
        img = open(a.backup, "rb").read()
        if len(img) != 0x800000:
            sys.exit("not an 8 MB screen-memory backup")
        first, count = (BOOT_BASE, BOOT_MAX) if a.boot else (BASE, MAX)
        frames = [img[(first + i) * BLOCK:(first + i) * BLOCK + FRAME] for i in range(count)]
        kb = Kb()
        r = write(kb, frames, 0xFF, 0, 0, 0, first, a.boot)
        print("original boot animation back" if a.boot else f"factory animations back: {r[1]} + {r[2]} frames")
        return
    if a.cmd == "boot":
        p = plan([a.gif], min(a.n or BOOT_MAX, BOOT_MAX), None, a.fit)
        name, raws, _, d = p[0]
        raws = raws[:BOOT_MAX]
        print(f"{name}: {len(raws)} frames at {d} ms (boot animation)")
        kb = Kb()
        write(kb, raws, len(raws), 0, d, 0, BOOT_BASE, True)
        print("installed as the boot animation (it just played once)")
        return
    if len(a.gif) > 2:
        sys.exit("two animations at most")
    p = plan(a.gif, a.n1, a.n2, a.fit)
    for name, raws, _, d in p:
        print(f"{name}: {len(raws)} frames at {d} ms")
    if a.cmd == "preview":
        cols = 6
        rows = sum((len(s) + cols - 1) // cols for _, _, s, _ in p)
        sheet = Image.new("RGB", (cols * (W + 4), rows * (H + 4)), (30, 30, 30))
        y = 0
        for _, _, shown, _ in p:
            for i, im in enumerate(shown):
                sheet.paste(im, ((i % cols) * (W + 4), (y + i // cols) * (H + 4)))
            y += (len(shown) + cols - 1) // cols
        sheet.save(a.o)
        print("wrote", a.o)
        return
    kb = Kb()
    frames = [f for _, raws, _, _ in p for f in raws]
    n1 = len(p[0][1])
    n2 = len(p[1][1]) if len(p) > 1 else 0
    d1 = p[0][3]
    d2 = p[1][3] if len(p) > 1 else d1
    r = write(kb, frames, n1, n2, d1, d2)
    print(f"installed: animation 1 {r[1]} frames, animation 2 {r[2]} frames (Fn+End / Fn+Home)")


if __name__ == "__main__":
    main()
