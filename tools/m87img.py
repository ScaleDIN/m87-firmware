#!/usr/bin/env python3
"""
m87img - convert pictures to and from the M87's LCD flash formats (see ../SCREEN_FORMAT.md).

Offline only: this tool never talks to the keyboard. `packets` just prints what an upload would send,
and that upload protocol isn't verified on hardware yet.

  python m87img.py sprite icon.png --at 10,20 -o icon.bin    # 8-byte header + RGB565 (status-screen sprites)
  python m87img.py frame  pic.png -o frame.bin               # one raw 240x135 frame (0xFD20 bytes)
  python m87img.py anim   clip.gif --slot 1 -o outdir        # frames + flash addresses for animation 1 or 2
  python m87img.py decode frame.bin -o check.png             # turn a .bin back into a PNG to check it
  python m87img.py packets frame.bin --kind anim --offset 0  # print the upload reports (dry run)

Requires Pillow (pip install pillow).
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import sys

from PIL import Image, ImageSequence

W, H = 240, 135                         # panel in landscape, as the stock firmware drives it
FRAME_BYTES = W * H * 2                 # 0xFD20
FULL_IMAGE_BYTES = FRAME_BYTES + 8      # 0xFD28: full-screen image *with* header (static pictures)
BLOCK = 0x10000                         # one 64 KB flash block per animation frame
ANIM_BASE_BLOCK = 0x3B                  # frames start at 0x3B0000
FLASH_SIZE = 0x800000                   # 8 MB external SPI NOR (JEDEC 5E/16, Zbit 64 Mbit)
MAX_FRAMES_TOTAL = FLASH_SIZE // BLOCK - ANIM_BASE_BLOCK   # 69, shared by both animations
ASSET_LIMIT = 0x90000                   # asset (sprite) writes must stay below this address

# upload interface: HID usage page 0xFF1C, usage 0x92, report id 4 (63-byte OUT, 7-byte IN)
UPLOAD_REPORT_ID = 0x04
CMD_HOST_ACTIVE = 0x01                  # set "host active" flag
CMD_HOST_DONE = 0x02                    # clear it; closes an open flash session
CMD_SETTINGS2 = 0x03                    # second settings record (internal flash 0x82000)
CMD_CFG_WRITE = 0x05                    # write into current lighting/screen config record
CMD_CFG_NEW = 0x06                      # same; offset 0 starts a new 64-byte record
CMD_WRITE_ANIM = 0x21                   # flash addr = 0x3B0000 + offset          (no auto-erase)
CMD_WRITE_HI = 0x22                     # flash addr = 0x90000 + offset           (offset 0: erase blocks 9..end of anims)
CMD_SESSION = 0x23                      # open flash session
CMD_WRITE_ASSET = 0x24                  # flash addr = offset (< 0x90000)         (offset 0: erase blocks 0..8)
CMD_WRITE_RAW = 0x34                    # flash addr = offset (< 0x800000)        (offset 0: erase whole chip)
MAX_PAYLOAD = 56                        # 64-byte report - 8-byte header
ERASING = {CMD_WRITE_HI: "erases 0x090000 .. end of animations (incl. the unknown 0x090000-0x3AFFFF area)",
           CMD_WRITE_ASSET: "erases the asset region 0x000000-0x08FFFF (factory icons/pictures; no backup possible)",
           CMD_WRITE_RAW: "erases the WHOLE external flash (factory icons/pictures; no backup possible)"}

# lighting/screen config record (= struct at DLM 0x80520), stock defaults from the firmware image
STOCK_CONFIG = bytes.fromhex(     # copied from stock_fw.bin, DLM 0x80520 (flash 0x20022A60), 64 bytes
    "0001040200ffffffff0000000000000000000000ff000000000b0000000402ff"
    "00002d00000c0004122301640000180000000000000000000000000000000000")
CFG_ANIM1_FRAMES, CFG_ANIM2_FRAMES, CFG_DELAY, CFG_SCREEN_PAGE = 0x22, 0x2E, 0x2B, 0x21


# ---------------------------------------------------------------- pixels

def to_rgb565_be(img: Image.Image) -> bytes:
    """Row-major RGB565, high byte first (the bytes are DMA'd straight to the ST7789)."""
    import numpy as np
    a = np.asarray(img.convert("RGB"), dtype=np.uint16)
    v = ((a[..., 0] & 0xF8) << 8) | ((a[..., 1] & 0xFC) << 3) | (a[..., 2] >> 3)
    return v.astype(">u2").tobytes()


def from_rgb565_be(data: bytes, w: int, h: int) -> Image.Image:
    if len(data) != w * h * 2:
        raise ValueError(f"expected {w * h * 2} bytes for {w}x{h}, got {len(data)}")
    px = []
    for (v,) in struct.iter_unpack(">H", data):
        r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
        px.append(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    img = Image.new("RGB", (w, h))
    img.putdata(px)
    return img


def fit_screen(img: Image.Image, mode: str = "fit", bg=(0, 0, 0)) -> Image.Image:
    """Scale to 240x135: 'fit' letterboxes, 'fill' crops, 'stretch' ignores aspect ratio."""
    img = img.convert("RGB")
    if mode == "stretch":
        return img.resize((W, H), Image.LANCZOS)
    sw, sh = W / img.width, H / img.height
    s = min(sw, sh) if mode == "fit" else max(sw, sh)
    nw, nh = max(1, round(img.width * s)), max(1, round(img.height * s))
    scaled = img.resize((nw, nh), Image.LANCZOS)
    canvas = Image.new("RGB", (W, H), bg)
    canvas.paste(scaled, ((W - nw) // 2, (H - nh) // 2))
    return canvas


# ---------------------------------------------------------------- containers

def encode_sprite(img: Image.Image, x: int, y: int) -> bytes:
    """Status-screen sprite: header x0,y0,x1,y1 (big-endian u16, x1/y1 exclusive) + RGB565 BE pixels."""
    img = img.convert("RGB")
    x1, y1 = x + img.width, y + img.height
    if not (0 <= x < x1 <= W and 0 <= y < y1 <= H):
        raise ValueError(f"sprite {img.width}x{img.height} at ({x},{y}) doesn't fit on the {W}x{H} screen")
    return struct.pack(">HHHH", x, y, x1, y1) + to_rgb565_be(img)


def decode_sprite(data: bytes):
    x0, y0, x1, y1 = struct.unpack_from(">HHHH", data)
    w, h = x1 - x0, y1 - y0
    return x0, y0, from_rgb565_be(data[8:8 + w * h * 2], w, h)


def encode_frame(img: Image.Image, mode: str = "fit") -> bytes:
    """Animation frame: raw 240x135 RGB565 BE, no header (read with length 0xFD20)."""
    if img.size != (W, H):
        img = fit_screen(img, mode)
    data = to_rgb565_be(img)
    assert len(data) == FRAME_BYTES
    return data


def anim_frame_address(slot: int, index: int, frames_in_slot1: int) -> int:
    """Where frame `index` of animation `slot` lives (both share blocks 0x3B..0x7F)."""
    if slot not in (1, 2):
        raise ValueError("slot must be 1 or 2")
    block = ANIM_BASE_BLOCK + index + (frames_in_slot1 if slot == 2 else 0)
    if block >= FLASH_SIZE // BLOCK:
        raise ValueError(f"frame doesn't fit: both animations together are limited to {MAX_FRAMES_TOTAL} frames")
    return block * BLOCK


def gif_frames(path: str, mode: str = "fit", max_frames: int = MAX_FRAMES_TOTAL):
    """-> (list of 240x135 RGB images, first frame duration in ms)."""
    src = Image.open(path)
    frames, durations = [], []
    for f in ImageSequence.Iterator(src):
        frames.append(fit_screen(f.convert("RGBA").convert("RGB"), mode))
        durations.append(f.info.get("duration", 100))
        if len(frames) == max_frames:
            break
    return frames, (durations[0] if durations else 100)


def plan_animation(frames: list[bytes], slot: int, frames_in_slot1: int = 0):
    """-> list of (flash_address, upload_offset, frame_bytes). upload_offset is relative to 0x3B0000.

    Slot 2 is stored right after slot 1, so it needs slot 1's frame count. Note that a new slot 1 with a
    different length moves where slot 2 must start (re-upload slot 2 afterwards)."""
    n1 = len(frames) if slot == 1 else frames_in_slot1
    total = n1 + (len(frames) if slot == 2 else 0)
    if total > MAX_FRAMES_TOTAL:
        raise ValueError(f"{total} frames requested; both animations together are limited to {MAX_FRAMES_TOTAL}")
    out = []
    for i, fb in enumerate(frames):
        addr = anim_frame_address(slot, i, n1)
        out.append((addr, addr - ANIM_BASE_BLOCK * BLOCK, fb))
    return out


# ---------------------------------------------------------------- upload reports (dry run only)

def report(cmd: int, offset: int = 0, payload: bytes = b"") -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too long for one report")
    hdr = bytes([UPLOAD_REPORT_ID, 0, 0, cmd, len(payload), offset & 0xFF, (offset >> 8) & 0xFF, (offset >> 16) & 0xFF])
    return hdr + payload + bytes(MAX_PAYLOAD - len(payload))


def is_erasing(rep: bytes) -> bool:
    """True if the firmware would erase external flash on receiving this report (cmd 0x22/0x24/0x34 at offset 0)."""
    return rep[3] in ERASING and rep[5] == rep[6] == rep[7] == 0


def upload_reports(cmd: int, offset: int, data: bytes, allow_erase: bool = False) -> list[bytes]:
    """64-byte reports: [0x04, 0, 0, cmd, len, addr24 LE] + payload (<= 56 bytes), zero padded.

    The keyboard echoes each 8-byte header as its ack and page-programs `len` bytes at the command's address.
    Target blocks must already be erased. A write that starts at offset 0 with 0x22/0x24/0x34 triggers an
    erase of factory content first, so it's refused unless allow_erase=True. Not verified on hardware.
    """
    if cmd == CMD_WRITE_ASSET and offset + len(data) > ASSET_LIMIT:
        raise ValueError("asset writes must stay below 0x90000")
    if cmd == CMD_WRITE_ANIM and ANIM_BASE_BLOCK * BLOCK + offset + len(data) > FLASH_SIZE:
        raise ValueError("animation write runs past the end of the 8 MB flash")
    if cmd == CMD_WRITE_RAW and offset + len(data) > FLASH_SIZE:
        raise ValueError("write runs past the end of the 8 MB flash")
    if cmd in ERASING and offset == 0 and not allow_erase:
        raise ValueError(f"cmd 0x{cmd:02X} at offset 0 {ERASING[cmd]}; refused (allow_erase=False)")
    reps = []
    for pos in range(0, max(len(data), 1), MAX_PAYLOAD):
        reps.append(report(cmd, offset + pos, data[pos:pos + MAX_PAYLOAD]))
    return reps


def config_record(anim1_frames: int, anim2_frames: int, delay_ms: int, screen_page: int | None = None,
                  base: bytes = STOCK_CONFIG) -> bytes:
    """A 64-byte lighting/screen config record. Fields we don't set keep `base` (stock defaults)."""
    if anim1_frames + anim2_frames > MAX_FRAMES_TOTAL:
        raise ValueError(f"animations together are limited to {MAX_FRAMES_TOTAL} frames")
    if not 0 < delay_ms <= 0xFFFF:
        raise ValueError("delay must be 1..65535 ms")
    rec = bytearray(base)
    rec[CFG_ANIM1_FRAMES], rec[CFG_ANIM2_FRAMES] = anim1_frames, anim2_frames
    struct.pack_into("<H", rec, CFG_DELAY, delay_ms)
    if screen_page is not None:
        rec[CFG_SCREEN_PAGE] = screen_page
    return bytes(rec)


def config_reports(rec: bytes) -> list[bytes]:
    """New record (cmd 0x06 at offset 0 starts it), then the remaining bytes into the same record."""
    assert len(rec) == 64
    return [report(CMD_CFG_NEW, 0, rec[:MAX_PAYLOAD]), report(CMD_CFG_NEW, MAX_PAYLOAD, rec[MAX_PAYLOAD:])]


def upload_plan(anim1: list[bytes], anim2: list[bytes], delay_ms: int, erase_hi_region: bool = False) -> list[bytes]:
    """Every report for replacing both animations, in order (dry run; nothing is sent).

    There's no frames-only erase. The only erase that covers 0x3B0000+ without touching the assets is
    cmd 0x22 at offset 0, which also wipes 0x090000-0x3AFFFF (contents unknown, can't be backed up), and its
    extent depends on the frame counts the keyboard booted with (stock: 69 frames = to the end of flash).
    So the plan is refused unless erase_hi_region=True.
    """
    if not erase_hi_region:
        raise ValueError("no frames-only erase exists: replacing animations needs cmd 0x22@0, which also wipes "
                         "0x090000-0x3AFFFF (unknown, unrecoverable). Pass erase_hi_region=True to accept that.")
    plan = [report(CMD_HOST_ACTIVE), report(CMD_SESSION)]
    plan += upload_reports(CMD_WRITE_HI, 0, b"", allow_erase=True)          # erase only (zero-length write)
    for addr, off, fb in plan_animation(anim1, 1) + plan_animation(anim2, 2, len(anim1)):
        plan += upload_reports(CMD_WRITE_ANIM, off, fb)
    plan += config_reports(config_record(len(anim1), len(anim2), delay_ms))
    plan.append(report(CMD_HOST_DONE))
    return plan                                                            # then re-plug the keyboard


# ---------------------------------------------------------------- CLI

def _xy(s):
    x, y = (int(v, 0) for v in s.split(","))
    return x, y


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("sprite"); p.add_argument("image"); p.add_argument("--at", type=_xy, default=(0, 0))
    p.add_argument("-o", "--out", required=True)
    p = sub.add_parser("frame"); p.add_argument("image"); p.add_argument("-o", "--out", required=True)
    p.add_argument("--mode", choices=["fit", "fill", "stretch"], default="fit")
    p = sub.add_parser("anim"); p.add_argument("gif"); p.add_argument("--slot", type=int, choices=[1, 2], default=1)
    p.add_argument("--slot1-frames", type=int, default=0, help="frame count of animation 1 (needed for slot 2)")
    p.add_argument("--mode", choices=["fit", "fill", "stretch"], default="fit")
    p.add_argument("-o", "--outdir", required=True)
    p = sub.add_parser("decode"); p.add_argument("bin"); p.add_argument("-o", "--out", required=True)
    p = sub.add_parser("packets"); p.add_argument("bin"); p.add_argument("--kind", choices=["anim", "asset"], default="anim")
    p.add_argument("--offset", type=lambda s: int(s, 0), default=0); p.add_argument("--limit", type=int, default=3)
    p = sub.add_parser("upload-plan", help="dry run: every report needed to replace both animations")
    p.add_argument("gif1"); p.add_argument("gif2", nargs="?")
    p.add_argument("--delay-ms", type=int, default=None, help="default: first GIF frame's duration")
    p.add_argument("--mode", choices=["fit", "fill", "stretch"], default="fit")
    p.add_argument("--i-accept-wiping-0x90000-0x3AFFFF", dest="erase_hi", action="store_true")
    p.add_argument("--limit", type=int, default=6)
    a = ap.parse_args(argv)

    if a.cmd == "sprite":
        data = encode_sprite(Image.open(a.image), *a.at)
        open(a.out, "wb").write(data)
        print(f"{a.out}: {len(data)} bytes (0x{len(data):X}) = 8-byte header + {(len(data) - 8) // 2} px")
    elif a.cmd == "frame":
        data = encode_frame(Image.open(a.image), a.mode)
        open(a.out, "wb").write(data)
        print(f"{a.out}: {len(data)} bytes (0x{len(data):X})")
    elif a.cmd == "anim":
        frames, delay_ms = gif_frames(a.gif, a.mode)
        plan = plan_animation([encode_frame(f) for f in frames], a.slot, a.slot1_frames)
        os.makedirs(a.outdir, exist_ok=True)
        manifest = {"slot": a.slot, "frames": len(plan), "gif_first_frame_delay_ms": delay_ms,
                    "note": "frame delay units in the keyboard's config are not decoded yet", "frames_list": []}
        for i, (addr, off, fb) in enumerate(plan):
            name = f"frame_{i:02d}_at_{addr:06X}.bin"
            open(os.path.join(a.outdir, name), "wb").write(fb)
            manifest["frames_list"].append({"file": name, "flash_addr": f"0x{addr:06X}", "upload_offset": f"0x{off:06X}"})
        json.dump(manifest, open(os.path.join(a.outdir, "manifest.json"), "w"), indent=1)
        print(f"{len(plan)} frames -> {a.outdir} (flash 0x{plan[0][0]:06X}..0x{plan[-1][0] + BLOCK - 1:06X})")
    elif a.cmd == "decode":
        data = open(a.bin, "rb").read()
        if len(data) == FRAME_BYTES:
            img = from_rgb565_be(data, W, H)
        else:
            x, y, img = decode_sprite(data)
            print(f"sprite at ({x},{y}) size {img.width}x{img.height}")
        img.save(a.out)
        print(f"wrote {a.out}")
    elif a.cmd == "packets":
        data = open(a.bin, "rb").read()
        reps = upload_reports(CMD_WRITE_ANIM if a.kind == "anim" else CMD_WRITE_ASSET, a.offset, data)
        print(f"{len(reps)} reports (dry run, nothing sent)")
        for i, r in enumerate(reps[:a.limit]):
            print(f"{i:5d}: {r.hex(' ')}")
    elif a.cmd == "upload-plan":
        f1, d1 = gif_frames(a.gif1, a.mode)
        f2, _ = gif_frames(a.gif2, a.mode) if a.gif2 else ([], 0)
        delay = a.delay_ms or d1 or 100
        try:
            plan = upload_plan([encode_frame(f) for f in f1], [encode_frame(f) for f in f2], delay, a.erase_hi)
        except ValueError as e:
            print("REFUSED:", e)
            return 2
        erases = [r for r in plan if is_erasing(r)]
        print(f"{len(plan)} reports (dry run, nothing sent): anim1 {len(f1)} frames, anim2 {len(f2)} frames, "
              f"{delay} ms/frame, {len(erases)} erasing report(s)")
        for i, r in enumerate(plan[:a.limit]):
            print(f"{i:6d}: {r[:16].hex(' ')} ...{'   <-- ERASES' if is_erasing(r) else ''}")
        print("   ...")
        for i, r in list(enumerate(plan))[-3:]:
            print(f"{i:6d}: {r[:16].hex(' ')} ...")
        print("After sending: re-plug the keyboard so it loads the new frame counts and delay.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
