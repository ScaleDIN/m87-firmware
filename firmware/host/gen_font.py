"""Generate firmware/src/lcd_font.c: anti-aliased fonts for the status page (v0.7): our own stroke font (no font
files) plus three open-licence families rendered with Pillow from firmware/host/fonts/ (see FAMILIES). Every glyph is a set of strokes (polylines and elliptical arcs) on a grid that
is 14 units tall (cap height, baseline at y = 14, y grows downwards); a font = scale + stroke width. Pixels are
4-bit coverage (16 levels), from 4x4 supersampling, two pixels per byte (high nibble first), rows padded to bytes.

    python firmware/host/gen_font.py             (test_lcd.py checks the committed file is up to date)
    python firmware/host/gen_font.py --png out.png    (a sheet of every font, to look at)
"""
import math
import struct
import zlib
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "firmware", "src", "lcd_font.c")
OUT_JS = os.path.join(ROOT, "webui", "ui", "fonts.js")      # the same fonts for the settings page's preview
OUT_PACK = os.path.join(os.path.dirname(OUT), "lcd_font_pack.bin")
JS_SETS = {}


def arc(cx, cy, rx, ry, a0, a1, n=None):
    """points on an ellipse from angle a0 to a1 (degrees, 0 = right, 90 = down since y grows downwards)"""
    if n is None:
        n = max(6, int(abs(a1 - a0) / 6))
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def L(*pts):
    return [list(pts)]


def dot(x, y):
    return [[(x, y)]]


def tangent_deg(cx, cy, r, px, py, side):
    """angle (degrees, as arc()) of the point where a line from (px, py) touches the circle; side +1 / -1 picks one"""
    d = math.hypot(px - cx, py - cy)
    return math.degrees(math.atan2(py - cy, px - cx)) + side * math.degrees(math.acos(r / d))


T9 = tangent_deg(4, 4, 4, 1.8, 14, -1)       # right side of the 9's bowl (~35 deg)
T6 = tangent_deg(4, 10, 4, 6.2, 0, -1)       # left side of the 6's bowl (~215 deg), the 9 turned round


# glyph -> (advance width in units, [polylines]); the ink box starts at x = 0
G = {
    " ": (4, []),
    "0": (8, [arc(4, 7, 4, 7, 0, 360, 60)]),
    "1": (8, L((1.8, 3.2), (4.6, 0), (4.6, 14))),
    "2": (8, [arc(4, 4, 4, 4, 195, 360) + arc(4, 4, 4, 4, 0, 50)[1:] + [(0, 14), (8, 14)]]),
    "3": (8, [arc(4, 3.75, 3.75, 3.75, 205, 450), arc(4, 10.5, 4, 3.5, 270, 515)]),
    "4": (8, L((6, 14), (6, 0), (0, 10), (8.2, 10))),
    "5": (8, [[(7.5, 0), (1, 0), (0.6, 6.4)] + arc(4, 9.6, 4, 4.4, 228, 495)]),
    "6": (8, [[(6.2, 0)] + arc(4, 10, 4, 4, T6, T6 - 360, 60)]),       # stem flows into the bowl (tangent)
    "7": (8, L((0, 0), (8, 0), (2.6, 14))),
    "8": (8, [arc(4, 3.5, 3.5, 3.5, 90, 450, 40), arc(4, 10.5, 4, 3.5, 270, 630, 44)]),   # loops just touch at y 7
    "9": (8, [arc(4, 4, 4, 4, T9 - 360, T9, 60) + [(1.8, 14)]]),       # bowl flows into the tail (tangent)
    ":": (2, dot(1, 4.5) + dot(1, 12.5)),
    ".": (2, dot(1, 13.3)),
    ",": (2, L((1.4, 12.6), (0.4, 15.4))),
    "-": (6, L((0.5, 8), (5.5, 8))),
    "/": (6, L((6, 0), (0, 14))),
    "%": (10, [arc(2.2, 3, 2.2, 3, 0, 360, 24), arc(7.8, 11, 2.2, 3, 0, 360, 24), [(9, 0), (1, 14)]]),
    "A": (8.4, L((0, 14), (4.2, 0), (8.4, 14)) + L((1.5, 9.4), (6.9, 9.4))),
    "B": (8, [[(0, 7), (0, 0), (4.2, 0)] + arc(4.2, 3.5, 3.4, 3.5, 270, 450) + [(0, 7), (4.6, 7)] +
              arc(4.6, 10.5, 3.6, 3.5, 270, 450) + [(0, 14), (0, 7)]]),
    "C": (8.6, [arc(5, 7, 5, 7, -40, -320)]),
    "D": (8.6, [[(0, 0), (0, 14), (2.6, 14)] + arc(2.6, 7, 6, 7, 90, -90) + [(0, 0)]]),
    "E": (7.4, L((7.4, 0), (0, 0), (0, 14), (7.4, 14)) + L((0, 7), (6.2, 7))),
    "F": (7.2, L((7.2, 0), (0, 0), (0, 14)) + L((0, 7), (6, 7))),
    "G": (9, [arc(5, 7, 5, 7, -40, -360) + [(5.4, 7)]]),
    "H": (8, L((0, 0), (0, 14)) + L((8, 0), (8, 14)) + L((0, 7), (8, 7))),
    "I": (1, L((0.5, 0), (0.5, 14))),
    "J": (7, [[(6.4, 0), (6.4, 10.4)] + arc(3.2, 10.4, 3.2, 3.6, 0, 180)]),
    "K": (8, L((0, 0), (0, 14)) + L((8, 0), (0, 9)) + L((3, 5.7), (8.2, 14))),
    "L": (7, L((0, 0), (0, 14), (7, 14))),
    "M": (10, L((0, 14), (0, 0), (5, 10.5), (10, 0), (10, 14))),
    "N": (8, L((0, 14), (0, 0), (8, 14), (8, 0))),
    "O": (10, [arc(5, 7, 5, 7, 0, 360, 64)]),
    "P": (8, [[(0, 14), (0, 0), (4.3, 0)] + arc(4.3, 4, 3.7, 4, 270, 450) + [(0, 8)]]),
    "Q": (10, [arc(5, 7, 5, 7, 0, 360, 64), [(6, 10), (10.2, 14.6)]]),
    "R": (8, [[(0, 14), (0, 0), (4.3, 0)] + arc(4.3, 4, 3.7, 4, 270, 450) + [(0, 8)], [(4.2, 8), (8.2, 14)]]),
    "S": (8, [arc(4, 3.7, 3.9, 3.7, 330, 90) + arc(4, 10.6, 4.1, 3.4, 270, 515)]),
    "T": (8.4, L((0, 0), (8.4, 0)) + L((4.2, 0), (4.2, 14))),
    "U": (8, [[(0, 0), (0, 10)] + arc(4, 10, 4, 4, 180, 0) + [(8, 0)]]),
    "V": (8.6, L((0, 0), (4.3, 14), (8.6, 0))),
    "W": (12, L((0, 0), (3, 14), (6, 2.5), (9, 14), (12, 0))),
    "X": (8.4, L((0, 0), (8.4, 14)) + L((8.4, 0), (0, 14))),
    "Y": (8.4, L((0, 0), (4.2, 7.4), (8.4, 0)) + L((4.2, 7.4), (4.2, 14))),
    "Z": (8, L((0, 0), (8, 0), (0, 14), (8, 14))),
}

# Nixie: thin "cathode wire" digits on a 7-unit box (condensed, as in IN-12 / IN-14 tubes), in the widget colour
# (orange looks like a real tube). Digits only. v0.7 baked a glow into the coverage: it banded on the panel, dropped.
N9 = tangent_deg(3.5, 3.5, 3.5, 1.6, 14, -1)    # tail leaves the 9's bowl along its curve
N6 = tangent_deg(3.5, 10.5, 3.5, 5.4, 0, -1)    # and the 6 is the same cathode turned round
NX = {
    "0": (7, [arc(3.5, 7, 3.5, 7, 0, 360, 64)]),
    "1": (7, L((2.0, 1.6), (3.6, 0), (3.6, 14))),
    "2": (7, [arc(3.5, 3.6, 3.5, 3.6, 180, 360) + arc(3.5, 3.6, 3.5, 3.6, 0, 40)[1:] + [(0, 14), (7, 14)]]),
    "3": (7, [[(0.2, 0), (7, 0), (3.0, 5.6)] + arc(3.5, 9.9, 3.5, 4.1, 262, 495)]),
    "4": (7, L((5.4, 14), (5.4, 0), (0, 9.6), (7.2, 9.6))),
    "5": (7, [[(6.6, 0), (0.9, 0), (0.5, 6.2)] + arc(3.5, 9.7, 3.5, 4.3, 226, 495)]),
    "6": (7, [[(5.4, 0)] + arc(3.5, 10.5, 3.5, 3.5, N6, N6 - 360, 60)]),
    "7": (7, L((0, 0), (7, 0), (2.2, 14))),
    "8": (7, [arc(3.5, 3.4, 3.1, 3.4, 90, 450, 40), arc(3.5, 10.4, 3.5, 3.6, 270, 630, 44)]),
    "9": (7, [arc(3.5, 3.5, 3.5, 3.5, N9 - 360, N9, 60) + [(1.6, 14)]]),
    ":": (2, dot(1, 4.5) + dot(1, 11.5)),
    "-": (5, L((0.5, 8), (4.5, 8))),
    ".": (2, dot(1, 13.3)),
    ",": (2, L((1.4, 12.6), (0.4, 15.4))),
}
NIXIE = dict(table=NX, box=7, width=lambda cap: max(1.15, cap * 0.07), 
             spacing=3.2)

DIGITS = "0123456789:-,."        # "." for the all-digit dates
TEXT = " %,-./0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ"
DIGIT_CAPS = (14, 20, 28, 36, 46, 56)
TEXT_CAPS = (9, 11, 14, 18)
DESC = 2.0     # units below the baseline kept in every glyph box (",")
FONT_DIR = os.path.join(HERE, "fonts")

# Font families, chosen per widget (lcd_screen.h: widget colour byte bits 4-5). Each has digit fonts (clock and
# numbers) and text fonts (A-Z, digits, signs), each list small to large; a widget picks the largest that fits.
#   round  our stroke font (gen_font.py G)                         -- ours
#   lcd    True LCD NGE by scottykwok, seven-segment (CC BY-SA 3.0)  -- fonts/true-lcd-nge-license.txt
#   vga    PxPlus IBM VGA 8x16 by VileR, pixel font (CC BY-SA 4.0)   -- fonts/oldschool-pc-fonts-license.txt
#          stored once at its native 16 px, drawn 1x-5x pixel for pixel
#   jost   Jost by the Jost Project Authors, geometric sans (SIL OFL 1.1) -- fonts/OFL-Jost.txt
#   nixie  our tube-cathode digits (NX above)                       -- ours
FAMILIES = [                              # name, kind, (file, weight / native px), has its own text fonts
    ("round", "stroke", None, True),
    ("lcd", "ttf", ("true-lcd-nge.ttf", None), False),   # its letters are segment shapes: text uses round's
    ("vga", "pixel", ("PxPlus_IBM_VGA_8x16.ttf", 16), True),
    ("jost", "ttf", ("Jost.ttf", 480), True),
    ("nixie", "stroke", NIXIE, False),                   # ours; text uses round's
]


def has_glyph(path, ch):
    """the font maps this character (missing ones would draw the .notdef box)"""
    from fontTools.ttLib import TTFont
    if path not in _cmap_cache:
        _cmap_cache[path] = TTFont(os.path.join(FONT_DIR, path)).getBestCmap()
    return ch == " " or ord(ch) in _cmap_cache[path]


_cmap_cache = {}


def raster(ch, cap, width, digits_tab, table=None, box=8):
    """our stroke fonts: (w, h, pad, coverage rows), the pen at x = pad, the baseline at y = pad + cap"""
    adv, strokes = (table or G)[ch]
    s = cap / 14.0
    r = width / 2.0
    tab = digits_tab and ch in "0123456789"
    box_w = box if tab else adv
    off = (box_w - adv) / 2.0 if tab else 0.0
    pad = math.ceil(r) + 1
    w = int(math.ceil(box_w * s)) + 2 * pad
    h = int(math.ceil((14 + DESC) * s)) + 2 * pad
    segs = []
    for line in strokes:
        pts = [((x + off) * s + pad, y * s + pad) for x, y in line]
        if len(pts) == 1:
            segs.append((pts[0], pts[0], r * 1.25))           # dots a little heavier
        for a, b in zip(pts, pts[1:]):
            segs.append((a, b, r))
    cov = []
    for py in range(h):
        row = []
        for px in range(w):
            hit = 0
            for sy in range(4):
                for sx in range(4):
                    x, y = px + (sx + 0.5) / 4, py + (sy + 0.5) / 4
                    for (ax, ay), (bx, by), rr in segs:
                        dx, dy = bx - ax, by - ay
                        L2 = dx * dx + dy * dy
                        t = 0.0 if L2 == 0 else max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / L2))
                        qx, qy = ax + t * dx - x, ay + t * dy - y
                        if qx * qx + qy * qy <= rr * rr:
                            hit += 1
                            break
            v = min(15, round(hit * 15 / 16))
            row.append(v)
        cov.append(row)
    return w, h, pad, cov


def crop(cov, pen_x, base_y):
    """ink-tight box -> (w, h, xo, yo, rows): pixel (i, j) of the box is at (pen + xo + i, baseline + yo + j)"""
    rows = [r for r in range(len(cov)) if any(cov[r])]
    if not rows:
        return 0, 0, 0, 0, []
    cols = [c for c in range(len(cov[0])) if any(cov[r][c] for r in rows)]
    r0, r1, c0, c1 = rows[0], rows[-1] + 1, cols[0], cols[-1] + 1
    return c1 - c0, r1 - r0, c0 - pen_x, r0 - base_y, [row[c0:c1] for row in cov[r0:r1]]


def glyphs_stroke(chars, cap, digits, table=None, box=8, width=None, spacing=None):
    """round (defaults) or another stroke family (Nixie: its table, box, stroke width / spacing per cap)"""
    if width is None:
        width = max(1.6, cap * 0.115) if digits else max(1.45, cap * 0.16)
    else:
        width = width(cap)
    if spacing is None:
        spacing = 2.6 if digits else 2.7
    tab = table or G
    s = cap / 14.0
    out = []
    for ch in chars:
        w, h, pad, cov = raster(ch, cap, width, True, tab, box)
        adv = round(((box if ch in "0123456789" else tab[ch][0]) + spacing) * s)
        out.append((ch, adv) + crop(cov, pad, pad + cap))
    return out, round(DESC * s)


_ttf_cache = {}


def ttf(path, size, weight):
    from PIL import ImageFont
    key = (path, size, weight)
    if key not in _ttf_cache:
        f = ImageFont.truetype(os.path.join(FONT_DIR, path), size)
        if weight:
            f.set_variation_by_axes([weight])
        _ttf_cache[key] = f
    return _ttf_cache[key]


def glyphs_ttf(chars, cap, path, weight, ss=4, pixel_size=None):
    """TrueType glyphs: anti-aliased (4x4 supersampled) at the size where 'H' is `cap` px tall, or a pixel font at
    its native size (pixel_size, no smoothing). Digits share one advance (tabular), ink centred in it."""
    from PIL import Image, ImageDraw
    if pixel_size:
        ss, size = 1, pixel_size
    else:
        probe = ttf(path, 400, weight)
        hb = probe.getbbox("H", anchor="ls")
        size = cap * 400.0 / (hb[3] - hb[1])
    f = ttf(path, round(size * ss) if not pixel_size else size, weight)
    chars = "".join(ch for ch in chars if has_glyph(path, ch))
    adv = {ch: f.getlength(ch) / ss for ch in chars}
    dig = max(adv[c] for c in chars if c in "0123456789") if any(c in "0123456789" for c in chars) else 0
    out = []
    for ch in chars:
        a = dig if ch in "0123456789" else adv[ch]
        shift = (dig - adv[ch]) / 2 if ch in "0123456789" else 0
        m = cap + 4
        W, H = int(a + 2 * m) + 2, int(cap * 2 + 2 * m)
        base = m + cap
        img = Image.new("L", (W * ss, H * ss), 0)
        d = ImageDraw.Draw(img)
        if pixel_size:
            d.fontmode = "1"
        d.text(((m + shift) * ss, base * ss), ch, font=f, fill=255, anchor="ls")
        px = img.load()
        cov = []
        for y in range(H):
            row = []
            for x in range(W):
                t = sum(px[x * ss + i, y * ss + j] for j in range(ss) for i in range(ss))
                row.append(min(15, round(t * 15 / (255 * ss * ss))))
            cov.append(row)
        out.append((ch, round(a)) + crop(cov, m, base))
    return out, max(1, round(cap * 2 / 14))


def pack(glyphs):
    data = bytearray()
    table = []
    for ch, adv, w, h, xo, yo, rows in glyphs:
        off = len(data)
        for row in rows:
            for i in range(0, w, 2):
                data.append(row[i] << 4 | (row[i + 1] if i + 1 < w else 0))
        table.append((ord(ch), w, h, xo, yo, adv, off))
    assert len(data) < 65536
    table.sort()                                 # by character: lcd_status.c looks glyphs up by binary search
    return data, table


def digit_ink(table):
    """right end of the widest digit's ink past the pen (lcd_font_t.dink): numbers keep one width"""
    return max([xo + w - adv if w else 0 for c, w, h, xo, yo, adv, off in table if 48 <= c <= 57] or [0])


PACK = bytearray()                       # every set's glyph pixels, back to back: the font pack (lcd_font.h)
POFF = {}


def emit_set(out, name, glyphs):
    data, table = pack(glyphs)
    JS_SETS[name] = (data, table)
    POFF[name] = len(PACK)                 # the pixels go into the pack, not the image
    PACK.extend(bytes(data))
    out.append(f"static const lcd_glyph_t {name}_g[{len(table)}] = {{")
    for c, w, h, xo, yo, adv, off in table:
        out.append(f"    {{{c}, {w}, {h}, {xo}, {yo}, {adv}, {off}}},   /* {chr(c)!r} */")
    out.append("};")
    return len(data) + 8 * len(table), digit_ink(table)


def build():
    out = ["/* lcd_font.c - GENERATED by firmware/host/gen_font.py, do not edit. Fonts for the status page (lcd_status.c).",
           " * Glyph pixels: 4-bit coverage, 2 per byte (high nibble first), rows padded, cropped to the ink.",
           " * Families: round (ours); lcd = True LCD NGE by scottykwok (CC BY-SA 3.0); vga = PxPlus IBM VGA 8x16 by",
           " * VileR (CC BY-SA 4.0); nixie (ours); jost = Jost by the Jost Project Authors (SIL OFL 1.1). Licences: firmware/host/fonts/.",
           " * The glyph data of lcd and vga is an adaptation of those fonts and stays under their CC BY-SA licences. */",
           '#include "lcd_font.h"', ""]
    sizes = {}
    fams = []
    js_fams = []
    JS_SETS.clear()
    PACK.clear()
    POFF.clear()
    for fam, kind, src, own_text in FAMILIES:
        lists = {"d": [], "t": []}
        js_lists = {}
        total = 0
        if kind == "pixel":
            path, native = src
            hb = ttf(path, native, None).getbbox("H", anchor="ls")
            cap1 = hb[3] - hb[1]
            gl, desc = glyphs_ttf(TEXT, cap1, path, None, pixel_size=native)
            size, dink = emit_set(out, f"{fam}", gl)
            total += size
            for k, kind_ in [(s, "d") for s in (1, 2, 3, 4, 5)] + [(s, "t") for s in (1, 2)]:
                n = f"{fam}_{kind_}{k}"
                out.append(f"static const lcd_font_t {n} = {{{fam}_g, {POFF[fam]}u, {len(gl)}, {cap1 * k}, {desc * k}, {k}, {dink}}};")
                lists[kind_].append(n)
                js_lists.setdefault(kind_, []).append((fam, cap1 * k, desc * k, k))
        else:
            for kind_, caps, chars in (("d", DIGIT_CAPS, DIGITS), ("t", TEXT_CAPS if own_text else (), TEXT)):
                for cap in caps:
                    if kind == "stroke":
                        gl, desc = glyphs_stroke(chars, cap, kind_ == "d", **(src or {}))
                    else:
                        gl, desc = glyphs_ttf(chars, cap, src[0], src[1])
                    n = f"{fam}_{kind_}{cap}"
                    size, dink = emit_set(out, n, gl)
                    total += size
                    out.append(f"static const lcd_font_t {n} = {{{n}_g, {POFF[n]}u, {len(gl)}, {cap}, {desc}, 1, {dink}}};")
                    lists[kind_].append(n)
                    js_lists.setdefault(kind_, []).append((n, cap, desc, 1))
        for kind_ in "dt":
            if lists[kind_]:
                out.append(f"static const lcd_font_t *const {fam}_{kind_}[{len(lists[kind_])}] = {{" +
                           ", ".join("&" + n for n in lists[kind_]) + "};")
        fams.append((fam, len(lists["d"]), len(lists["t"])))
        js_fams.append((fam, js_lists.get("d", []), js_lists.get("t", [])))
        sizes[fam] = total
        out.append("")
    out.append(f"const lcd_family_t lcd_families[{len(fams)}] = {{")
    for fam, nd, nt in fams:
        out.append(f"    {{{fam}_d, {nd}, {fam + '_t' if nt else '0'}, {nt}}},   /* {fam} */")
    out.append("};")
    # seconds ring: end vector for k/60 of a turn, clockwise from 12 o'clock, screen coordinates (y down), x 4096
    vec = [(round(4096 * math.sin(2 * math.pi * k / 60)), round(-4096 * math.cos(2 * math.pi * k / 60)))
           for k in range(61)]
    out.append(f"const uint32_t lcd_font_pack_len = {len(PACK)}u;       /* the pack this build needs (lcd_font_pack.bin) */")
    out.append(f"const uint32_t lcd_font_pack_crc = 0x{zlib.crc32(bytes(PACK)):08X}u;")
    out.append("const int16_t lcd_ring_vec[61][2] = {")
    for i in range(0, 61, 6):
        out.append("    " + " ".join(f"{{{x}, {y}}}," for x, y in vec[i:i + 6]))
    out.append("};")
    return "\n".join(out) + "\n", sizes, js_text(js_fams, vec)


def js_text(js_fams, vec):
    """webui/ui/fonts.js: the same glyph data for the page's copy of the renderer (screen.js)"""
    import base64
    out = ["/* fonts.js - GENERATED by firmware/host/gen_font.py together with firmware/src/lcd_font.c, do not edit.",
           " * Same glyphs, same tables: screen.js draws the status page exactly as the keyboard does.",
           " * Font licences: see firmware/src/lcd_font.c (lcd, vga: CC BY-SA; jost: SIL OFL). */",
           "const M87F = (() => {",
           "  const b = (s) => Uint8Array.from(atob(s), (c) => c.charCodeAt(0));",
           "  const S = {};"]
    for name, (data, table) in JS_SETS.items():
        out.append(f"  S.{name} = {{ px: b('{base64.b64encode(bytes(data)).decode()}'), g: {{" +
                   ", ".join(f"{c}: [{w}, {h}, {xo}, {yo}, {adv}, {off}]" for c, w, h, xo, yo, adv, off in table) + "} };")
    out.append("  const F = (set, cap, desc, scale) => ({ px: S[set].px, g: S[set].g, cap, desc, scale });")
    out.append("  return {")
    out.append("    families: [")
    for fam, d, t in js_fams:
        out.append(f"      {{ name: '{fam}', digits: [" + ", ".join(f"F('{a}', {b_}, {c}, {k})" for a, b_, c, k in d) +
                   "], text: [" + ", ".join(f"F('{a}', {b_}, {c}, {k})" for a, b_, c, k in t) + "] },")
    out.append("    ],")
    out.append("    ring: [" + ", ".join(f"[{x}, {y}]" for x, y in vec) + "],")
    out.append("  };")
    out.append("})();")
    return "\n".join(out) + "\n"


def pack_file():
    """the font pack as installed at internal flash 0xB0000: 'M87F', version 1, 0, data length, data CRC-32, data"""
    return struct.pack("<IHHII", 0x4637384D, 1, 0, len(PACK), zlib.crc32(bytes(PACK))) + bytes(PACK)


def sheet_png(path):
    """every family at a few sizes, rendered from the generated tables"""
    import struct, zlib
    build()
    rows = []
    for fam, kind, src, own_text in FAMILIES:
        for kind_, cap, chars in (("d", 46, "0123456789:"), ("t", 18, "ABCDEFGHIJKLMNOPQRSTUVWXYZ 27 NOV"),
                                  ("t", 11, "CAPS NUM SCRL 12,345 KEYS 62 WPM")):
            if kind == "pixel":
                hb = ttf(src[0], src[1], None).getbbox("H", anchor="ls")
                gl, _ = glyphs_ttf(TEXT, hb[3] - hb[1], src[0], None, pixel_size=src[1])
                k = 4 if kind_ == "d" else (2 if cap == 18 else 1)
            elif kind == "stroke":
                if kind_ == "t" and not own_text:
                    continue
                gl, _ = glyphs_stroke(chars, cap, kind_ == "d", **(src or {}))
                k = 1
            else:
                gl, _ = glyphs_ttf(chars, cap, src[0], src[1])
                k = 1
            by = {g[0]: g for g in gl}
            H = 70
            line = [[0] * 900 for _ in range(H)]
            pen, base = 4, 56
            for ch in chars:
                g = by.get(ch)
                if not g:
                    continue
                _, adv, w, h, xo, yo, cov = g
                for j in range(h * k):
                    for i in range(w * k):
                        x, y = pen + xo * k + i, base + yo * k + j
                        if 0 <= x < 900 and 0 <= y < H:
                            line[y][x] = cov[j // k][i // k] * 17
                pen += adv * k
            rows += line
        rows += [[60] * 900 for _ in range(3)]
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    png = b"\x89PNG\r\n\x1a\n"
    for t, d in [(b"IHDR", struct.pack(">IIBBBBB", 900, len(rows), 8, 0, 0, 0, 0)), (b"IDAT", zlib.compress(raw)), (b"IEND", b"")]:
        png += struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(png)


if __name__ == "__main__":
    if "--png" in sys.argv:
        sheet_png(sys.argv[sys.argv.index("--png") + 1])
        sys.exit(0)
    text, sizes, js = build()
    packbin = pack_file()
    if "--check" in sys.argv:
        ok = (open(OUT, encoding="utf-8").read() == text and open(OUT_JS, encoding="utf-8").read() == js and
              os.path.exists(OUT_PACK) and open(OUT_PACK, "rb").read() == packbin)
        sys.exit(0 if ok else 1)
    open(OUT, "w", encoding="utf-8", newline="\n").write(text)
    open(OUT_JS, "w", encoding="utf-8", newline="\n").write(js)
    open(OUT_PACK, "wb").write(packbin)
    print(f"wrote {OUT_PACK} ({len(packbin)} bytes)")
    print(f"wrote {OUT} ({len(text)} bytes); font data per family: " +
          ", ".join(f"{k} {v / 1024:.1f} KB" for k, v in sizes.items()))
