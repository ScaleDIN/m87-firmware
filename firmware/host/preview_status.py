"""Status-page previews rendered by the firmware's own code (status_sim.dll), 3x enlarged, several in one PNG.

    python firmware/host/preview_status.py out.png
"""
import ctypes, os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
lib = ctypes.CDLL(os.path.join(HERE, "status_sim.dll" if os.name == "nt" else "status_sim.so"))
PACK = open(os.path.join(HERE, "..", "src", "lcd_font_pack.bin"), "rb").read()   # the font pack (font_pack.h)
lib.status_font_load.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
assert lib.status_font_load(PACK, len(PACK)) == 1, "font pack doesn't match lcd_font.c: run gen_font.py"

MODEL = dict(time_ok=1, hour=14, min=7, sec=38, wday=5, day=27, month=11, year=26, leds=0x02, wpm=62, keys=12345,
             link=1, link_st=3, blink=0, mac=0, bat=72, rssi=-62)
HIST = [0, 0, 12, 30, 45, 52, 61, 40, 0, 0, 22, 48, 66, 71, 58, 63, 70, 55, 41, 0, 0, 35, 62, 68, 74, 60, 52, 66, 70, 62]


def default_screen():
    b = ctypes.create_string_buffer(512)
    lib.status_default_screen(b)
    return bytearray(b.raw)


def frame(screen, page=0, band=5, **model):
    m = dict(MODEL, **model)
    v = (ctypes.c_uint32 * 17)(*[m[k] & 0xFF if k == "rssi" else m[k] for k in ("time_ok", "hour", "min", "sec", "wday", "day", "month", "year",
                                                 "leds", "wpm", "keys", "link", "link_st", "blink", "mac", "bat", "rssi")])
    hist = bytes(model.get("hist", HIST))
    fb = ctypes.create_string_buffer(240 * 135 * 2)
    lib.status_render(v, hist, bytes(screen), page, band, fb)
    return fb.raw


def widgets(*ws):
    """page bytes from (type, x, y, w, h, opt, color, arg) tuples"""
    out = bytearray(12 * 8)
    for i, w in enumerate(ws):
        out[i * 8:i * 8 + 8] = bytes(w)
    return out


def png(path, frames, scale=3, gap=12):
    W, H = 240 * scale, (135 * scale + gap) * len(frames) - gap
    rows = [bytearray(W * 3) for _ in range(H)]
    for n, fr in enumerate(frames):
        for y in range(135):
            line = bytearray()
            for x in range(240):
                v = fr[(y * 240 + x) * 2] << 8 | fr[(y * 240 + x) * 2 + 1]
                line += bytes(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31)) * scale
            for k in range(scale):
                rows[n * (135 * scale + gap) + y * scale + k][:] = line
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    data = b"\x89PNG\r\n\x1a\n"
    for t, d in [(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)), (b"IDAT", zlib.compress(raw, 6)), (b"IEND", b"")]:
        data += struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(data)


if __name__ == "__main__":
    s = default_screen()
    s2 = bytearray(s)
    s2[1] = 3
    P = 28                                              # widgets of page n at 28 + 96 n
    s2[P + 96:P + 192] = widgets((9, 0, 0, 12, 6, 0, 7, 0), (1, 0, 0, 12, 4, 3, 2, 5), (2, 0, 4, 12, 2, 3, 3, 0))
    s2[P + 192:P + 288] = widgets((9, 0, 0, 6, 3, 0, 7, 0), (9, 6, 0, 6, 3, 0, 7, 0), (5, 0, 0, 6, 3, 0, 6, 0),
                                  (6, 6, 0, 6, 3, 0, 3, 0), (7, 0, 3, 12, 2, 0, 5, 0), (8, 0, 5, 12, 1, 1, 3, 0))
    s2[412:428] = b"TYPED THIS HOUR\0"
    png(sys.argv[1] if len(sys.argv) > 1 else "status_preview.png",
        [frame(s), frame(s, time_ok=0, wpm=0, keys=347, leds=0), frame(s2, 1), frame(s2, 2)])
