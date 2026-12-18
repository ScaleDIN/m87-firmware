"""Offline tests for m87img (python test_m87img.py)."""
import os
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m87img as m  # noqa: E402
from PIL import Image  # noqa: E402


def test_constants_match_firmware():
    assert m.FRAME_BYTES == 0xFD20 and m.FULL_IMAGE_BYTES == 0xFD28
    assert m.MAX_FRAMES_TOTAL == 69 == 0x45          # firmware clamps frame counts to 0x45
    assert m.ANIM_BASE_BLOCK * m.BLOCK == 0x3B0000


def test_rgb565_byte_order():
    assert m.to_rgb565_be(Image.new("RGB", (1, 1), (255, 0, 0))) == b"\xF8\x00"
    assert m.to_rgb565_be(Image.new("RGB", (1, 1), (0, 255, 0))) == b"\x07\xE0"
    assert m.to_rgb565_be(Image.new("RGB", (1, 1), (0, 0, 255))) == b"\x00\x1F"


def test_sprite_sizes_match_stock_reads():
    # stock reads 0x550 bytes (26x26 icons) and 0x388 bytes (e.g. 32x14 battery icons)
    assert len(m.encode_sprite(Image.new("RGB", (26, 26)), 0, 0)) == 0x550
    assert len(m.encode_sprite(Image.new("RGB", (32, 14)), 0, 0)) == 0x388


def test_sprite_header_and_roundtrip():
    img = Image.new("RGB", (5, 3))
    img.putdata([(i * 40 % 256, i * 17 % 256, 200) for i in range(15)])
    data = m.encode_sprite(img, 10, 20)
    assert struct.unpack_from(">HHHH", data) == (10, 20, 15, 23)
    x, y, back = m.decode_sprite(data)
    assert (x, y, back.size) == (10, 20, (5, 3))
    assert m.to_rgb565_be(back) == m.to_rgb565_be(img)


def test_sprite_must_fit_screen():
    try:
        m.encode_sprite(Image.new("RGB", (30, 30)), 230, 0)
    except ValueError:
        return
    raise AssertionError("off-screen sprite accepted")


def test_frame_roundtrip_and_letterbox():
    src = Image.new("RGB", (100, 100), (255, 255, 255))
    data = m.encode_frame(src, "fit")
    assert len(data) == m.FRAME_BYTES
    back = m.from_rgb565_be(data, m.W, m.H)
    assert back.getpixel((0, 0)) == (0, 0, 0) and back.getpixel((120, 67)) == (255, 255, 255)
    assert m.encode_frame(back) == data


def test_animation_addressing():
    f = [bytes(m.FRAME_BYTES)] * 3
    p1 = m.plan_animation(f, 1)
    assert [a for a, _, _ in p1] == [0x3B0000, 0x3C0000, 0x3D0000]
    p2 = m.plan_animation(f[:2], 2, frames_in_slot1=3)
    assert [a for a, _, _ in p2] == [0x3E0000, 0x3F0000]         # slot 2 starts right after slot 1
    assert p2[0][1] == 0x30000                                    # upload offset relative to 0x3B0000


def test_frame_budget_is_shared():
    try:
        m.plan_animation([bytes(m.FRAME_BYTES)] * 10, 2, frames_in_slot1=60)
    except ValueError:
        pass
    else:
        raise AssertionError("70 frames accepted")
    assert len(m.plan_animation([bytes(m.FRAME_BYTES)] * 9, 2, frames_in_slot1=60)) == 9


STOCK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "flasher", "stock", "m87_stock_fw.bin")


def test_stock_config_matches_firmware_image():
    img = open(STOCK, "rb").read()
    off = 0x22540 + (0x80520 - 0x80000)            # .data load address in flash + struct offset
    assert m.STOCK_CONFIG == img[off:off + 64]
    assert m.STOCK_CONFIG[m.CFG_ANIM1_FRAMES] + m.STOCK_CONFIG[m.CFG_ANIM2_FRAMES] == m.MAX_FRAMES_TOTAL
    assert struct.unpack_from("<H", m.STOCK_CONFIG, m.CFG_DELAY)[0] == 100


def test_config_record_only_changes_requested_fields():
    rec = m.config_record(10, 5, 300)          # 0x012C: both delay bytes differ from stock 0x0064
    diff = [i for i in range(64) if rec[i] != m.STOCK_CONFIG[i]]
    assert diff == [m.CFG_ANIM1_FRAMES, m.CFG_DELAY, m.CFG_DELAY + 1, m.CFG_ANIM2_FRAMES]
    reps = m.config_reports(rec)
    assert [r[3] for r in reps] == [0x06, 0x06] and [r[5] for r in reps] == [0, 56] and [r[4] for r in reps] == [56, 8]
    assert reps[0][8:64] + reps[1][8:16] == rec


def test_erasing_writes_are_refused_by_default():
    for cmd in (m.CMD_WRITE_HI, m.CMD_WRITE_ASSET, m.CMD_WRITE_RAW):
        try:
            m.upload_reports(cmd, 0, bytes(10))
        except ValueError:
            continue
        raise AssertionError(f"erasing cmd 0x{cmd:02X}@0 not refused")
    assert m.is_erasing(m.upload_reports(m.CMD_WRITE_ASSET, 0, bytes(10), allow_erase=True)[0])
    assert not m.is_erasing(m.upload_reports(m.CMD_WRITE_ASSET, 0x100, bytes(10))[0])
    assert not any(m.is_erasing(r) for r in m.upload_reports(m.CMD_WRITE_ANIM, 0, bytes(200)))


def test_upload_plan_needs_explicit_consent_and_has_one_erase():
    f = [bytes(m.FRAME_BYTES)] * 2
    try:
        m.upload_plan(f, f[:1], 120)
    except ValueError:
        pass
    else:
        raise AssertionError("plan without consent")
    plan = m.upload_plan(f, f[:1], 120, erase_hi_region=True)
    assert [r[3] for r in plan[:3]] == [0x01, 0x23, 0x22] and m.is_erasing(plan[2]) and plan[2][4] == 0
    assert sum(m.is_erasing(r) for r in plan) == 1
    frame_reps = [r for r in plan if r[3] == 0x21]
    per = -(-m.FRAME_BYTES // m.MAX_PAYLOAD)
    assert len(frame_reps) == 3 * per
    offs = sorted({(r[5] | r[6] << 8 | r[7] << 16) & ~0xFFFF for r in frame_reps})
    assert offs == [0x00000, 0x10000, 0x20000]            # frames at 0x3B0000, 0x3C0000, 0x3D0000
    assert plan[-1][3] == 0x02 and [r[3] for r in plan[-3:-1]] == [0x06, 0x06]


def test_upload_reports_layout():
    data = bytes(range(130))
    reps = m.upload_reports(m.CMD_WRITE_ANIM, 0x10000, data)
    assert len(reps) == 3 and all(len(r) == 64 for r in reps)
    assert reps[0][:8] == bytes([4, 0, 0, 0x21, 56, 0x00, 0x00, 0x01])
    assert reps[1][:8] == bytes([4, 0, 0, 0x21, 56, 0x38, 0x00, 0x01])
    assert reps[2][4] == 130 - 112 and reps[2][8:8 + 18] == data[112:]
    assert b"".join(r[8:8 + r[4]] for r in reps) == data


def test_upload_bounds():
    for cmd, off in ((m.CMD_WRITE_ASSET, 0x8FFF0), (m.CMD_WRITE_ANIM, 0x450000 - 8)):
        try:
            m.upload_reports(cmd, off, bytes(32))
        except ValueError:
            continue
        raise AssertionError(f"out-of-range write accepted for cmd {cmd:#x}")


def test_cli_gif_to_anim():
    d = tempfile.mkdtemp()
    gif = os.path.join(d, "a.gif")
    frames = [Image.new("RGB", (60, 40), c) for c in ((255, 0, 0), (0, 255, 0), (0, 0, 255))]
    frames[0].save(gif, save_all=True, append_images=frames[1:], duration=80, loop=0)
    out = os.path.join(d, "out")
    assert m.main(["anim", gif, "--slot", "1", "-o", out]) == 0
    files = sorted(x for x in os.listdir(out) if x.endswith(".bin"))
    assert files == ["frame_00_at_3B0000.bin", "frame_01_at_3C0000.bin", "frame_02_at_3D0000.bin"]
    png = os.path.join(d, "check.png")
    assert m.main(["decode", os.path.join(out, files[1]), "-o", png]) == 0
    assert Image.open(png).getpixel((120, 67))[1] > 250


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn(); print("ok", name)
