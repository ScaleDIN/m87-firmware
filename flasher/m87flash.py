#!/usr/bin/env python3
"""
m87flash - USB HID OTA flasher for the M87 keyboard (Telink TLSR9511 / B91).

Reimplements the protocol of the vendor tool "M87 Firmware Update.exe" (Telink USB_OTA v1.0.0.7).
See ../FIRMWARE_NOTES.md for the protocol description.

Requires:  pip install hidapi      (provides the `hid` module)

Usage:
  python m87flash.py check  firmware.bin          # validate an image, no device needed
  python m87flash.py fixcrc firmware.bin out.bin  # rewrite size field + CRC trailer
  python m87flash.py list                         # list matching HID interfaces
  python m87flash.py version                      # read fw version/CRC from device
  python m87flash.py flash  firmware.bin          # flash (safety-checked, asks for confirmation)
  python m87flash.py restore                      # flash the pinned original firmware and verify it
  python m87flash.py extract-stock "M87 Firmware Update.exe" out.bin   # rebuild the original from the vendor tool
  python m87flash.py dump-packets firmware.bin    # print the OTA reports without a device
  python m87flash.py flash-info                   # (safe shell only) flash chip IDs
  python m87flash.py dump external ext.bin        # (safe shell only) read-only flash backup (internal|external)

Recovery rule (see ../RECOVERY.md): there is no separate bootloader. The USB updater lives inside the
running firmware, so `flash` only accepts the pinned stock image or images that declare the OTA
interface and carry the OTA_SAFE_MARKER, and it checks after every flash that the new firmware still
answers on the update interface.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import time
import zlib
from dataclasses import dataclass

VID = 0x320F
PID = 0x5055
USAGE_PAGE = 0xFFEF
REPORT_ID = 0x05
DEFAULT_OUT_LEN = 64          # OutputReportByteLength incl. report id (overridable)

CMD_ID = 0x01
CMD_OTA = 0x02
OTA_START = 0x01
OTA_END = 0x02

IMAGE_MAGIC_OFF = 0x20
IMAGE_MAGIC = b"KNLT"
IMAGE_SIZE_OFF = 0x18
MAX_IMAGE = 0x40000           # one OTA bank (banks at 0x00000 / 0x40000); stock is 0x23194
BLOCK = 16
BLOCKS_PER_REPORT = 3

# --- original firmware (extracted from "M87 Firmware Update.exe" v1.0.0.7, resource code_2M)
STOCK_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "stock", "m87_stock_fw.bin")
STOCK_SHA256 = "5c5cfe000dd20cd2a5e39def7d01fec659d1c88cc82565a62c4e29e8a8ddebd2"
STOCK_SIZE = 143764
STOCK_CRC = 0xE8EEF457
VENDOR_EXE_SHA256 = "290bd9c7369ccab7107521af59bf357ad8a2e076edbc52861620a4f0455c1b4a"

# --- what a non-stock image must contain before we will flash it
# HID report descriptor of the OTA interface (usage page 0xFFEF, report id 5), as in the stock firmware
OTA_DESCRIPTOR_SIG = bytes.fromhex("06efff0900a1018505")
# Our own firmware must embed this string next to its OTA server. It declares that the image implements
# the stock OTA protocol *including* the bank-swap rule (write to the bank it is NOT running from).
OTA_SAFE_MARKER = b"M87-OTA-SAFE-v1"
# our firmware sets this bit in its version reply if its boot-time flash-write self-test failed
SELFTEST_FAILED_BIT = 0x80000000


# --------------------------------------------------------------------------- image

def telink_crc32(data: bytes) -> int:
    """Telink B91 image CRC: CRC-32 (init 0xFFFFFFFF, reflected, no final XOR)."""
    return (~zlib.crc32(data)) & 0xFFFFFFFF


@dataclass
class ImageInfo:
    size: int
    file_size: int
    version: int
    crc_stored: int
    crc_calc: int
    magic_ok: bool

    @property
    def problems(self) -> list[str]:
        p = []
        if not self.magic_ok:
            p.append(f"missing '{IMAGE_MAGIC.decode()}' magic at 0x{IMAGE_MAGIC_OFF:X}")
        if self.size != self.file_size:
            p.append(f"size field 0x{self.size:X} != file size 0x{self.file_size:X}")
        if self.size > MAX_IMAGE:
            p.append(f"image larger than 0x{MAX_IMAGE:X}")
        if self.crc_stored in (0, 0xFFFFFFFF):
            p.append("CRC trailer is 0 / 0xFFFFFFFF (vendor tool rejects this)")
        if self.crc_stored != self.crc_calc:
            p.append(f"CRC trailer 0x{self.crc_stored:08X} != computed 0x{self.crc_calc:08X}")
        if (self.size - 4) % BLOCK:
            p.append(f"size-4 (0x{self.size - 4:X}) is not a multiple of 16: the stock updater rejects this "
                     f"with status 11 (re-run `fixcrc --append` on the unpadded image)")
        return p


def inspect_image(img: bytes) -> ImageInfo:
    if len(img) < 0x40:
        raise ValueError("file too small to be a Telink image")
    size = struct.unpack_from("<I", img, IMAGE_SIZE_OFF)[0]
    n = min(size, len(img)) if size >= 8 else len(img)
    return ImageInfo(
        size=size,
        file_size=len(img),
        version=struct.unpack_from("<I", img, 2)[0],
        crc_stored=struct.unpack_from("<I", img, n - 4)[0],
        crc_calc=telink_crc32(img[: n - 4]),
        magic_ok=img[IMAGE_MAGIC_OFF:IMAGE_MAGIC_OFF + 4] == IMAGE_MAGIC,
    )


def sha256(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def is_stock(img: bytes) -> bool:
    return sha256(img) == STOCK_SHA256


def recovery_problems(img: bytes) -> list[str]:
    """Reasons this image could leave the keyboard without a working USB updater ([] = OK)."""
    if is_stock(img):
        return []
    p = []
    if OTA_DESCRIPTOR_SIG not in img:
        p.append("no OTA HID interface descriptor (usage page 0xFFEF, report id 5) in the image")
    if OTA_SAFE_MARKER not in img:
        p.append(f"missing marker {OTA_SAFE_MARKER.decode()!r} (image doesn't declare a bank-safe OTA server)")
    return p


def load_stock(path: str = STOCK_PATH) -> bytes:
    img = _load(path)
    if not is_stock(img):
        raise ValueError(f"{path} does not match the pinned stock SHA-256; refusing to use it")
    return img


def extract_stock_from_exe(exe: bytes) -> bytes:
    """Rebuild the stock image from the vendor updater (resource code_2M: 48x 0x56, BE size @48, image @256)."""
    i = exe.find(b"\x56" * 48)
    while i != -1:
        size = int.from_bytes(exe[i + 48:i + 52], "big")
        img = exe[i + 256:i + 256 + size]
        if 0 < size < MAX_IMAGE and is_stock(img):
            return img
        i = exe.find(b"\x56" * 48, i + 1)
    raise ValueError("stock image not found in this file (wrong updater version?)")


def fix_image(img: bytes, append_crc: bool) -> bytes:
    """Set size field and CRC trailer. append_crc=True pads the image with 0xFF to a 16-byte boundary and
    appends the CRC; otherwise the last 4 bytes are overwritten.

    The stock updater requires (size - 4) to be a multiple of 16, i.e. the CRC must start a fresh
    16-byte OTA block; it checks `last_block_index * 16 == size - 4` at the end (status 11 otherwise,
    confirmed on the keyboard)."""
    b = bytearray(img)
    if append_crc:
        while len(b) % BLOCK:
            b.append(0xFF)
        b += b"\0\0\0\0"
    struct.pack_into("<I", b, IMAGE_SIZE_OFF, len(b))
    struct.pack_into("<I", b, len(b) - 4, telink_crc32(bytes(b[:-4])))
    return bytes(b)


# --------------------------------------------------------------------------- protocol

def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if (crc ^ byte) & 1 else 0)
            byte >>= 1
    return crc


def _report(payload: bytes, out_len: int) -> bytes:
    """[report id] + payload, padded with 0xFF to out_len (out_len includes the report id)."""
    if 1 + len(payload) > out_len:
        raise ValueError("payload too large for report")
    return bytes([REPORT_ID]) + payload + b"\xFF" * (out_len - 1 - len(payload))


def build_ota_reports(img: bytes, out_len: int = DEFAULT_OUT_LEN) -> list[bytes]:
    """All host->device reports for one OTA session, in order (same bytes as the vendor tool)."""
    reports = [_report(bytes([CMD_OTA, 2, 0, OTA_START, 0xFF]), out_len)]
    padded = img + b"\xFF" * (-len(img) % BLOCK)
    nblocks = len(padded) // BLOCK
    if nblocks > 0x10000:
        raise ValueError("image too large for 16-bit block index")
    for first in range(0, nblocks, BLOCKS_PER_REPORT):
        body = bytearray()
        for idx in range(first, min(first + BLOCKS_PER_REPORT, nblocks)):
            blk = struct.pack("<H", idx) + padded[idx * BLOCK:(idx + 1) * BLOCK]
            body += blk + struct.pack("<H", crc16_modbus(blk))
        reports.append(_report(bytes([CMD_OTA, len(body), 0]) + body, out_len))
    last = nblocks - 1
    reports.append(_report(bytes([CMD_OTA, 6, 0, OTA_END, 0xFF])
                           + struct.pack("<HH", last, (-last) & 0xFFFF), out_len))
    return reports


def version_report(out_len: int = DEFAULT_OUT_LEN) -> bytes:
    return _report(bytes([CMD_ID, 0, 0]), out_len)


def parse_input(rep: bytes):
    """Returns ('version', ver, crc) | ('result', status) | ('other', bytes)."""
    if len(rep) >= 12 and rep[:4] == bytes([REPORT_ID, CMD_ID, 8, 0]):
        ver, crc = struct.unpack_from("<II", rep, 4)
        return ("version", ver, crc)
    if len(rep) >= 7 and rep[:6] == bytes([REPORT_ID, CMD_OTA, 3, 0, 6, 0xFF]):
        return ("result", rep[6])
    return ("other", bytes(rep))


# --------------------------------------------------------------------------- device

def _hid():
    try:
        import hid  # type: ignore
    except ImportError:
        sys.exit("The 'hid' module is missing: pip install hidapi")
    return hid


def _is_bluetooth(d) -> bool:
    """A keyboard paired over Bluetooth shows up with the same VID / PID / usage page (firmware v0.10 has the
    settings report there too), but it refuses firmware updates: only ever flash over the USB cable."""
    path = d.get("path") or b""
    return d.get("interface_number", 0) < 0 or b"00001812-0000-1000-8000-00805f9b34fb" in path.lower()


def find_interfaces(vid=VID, pid=PID, usage_page=USAGE_PAGE):
    return [d for d in _hid().enumerate(vid, pid) if d.get("usage_page") == usage_page and not _is_bluetooth(d)]


class Device:
    def __init__(self, path: bytes, out_len: int):
        self.dev = _hid().device()
        self.dev.open_path(path)
        self.out_len = out_len

    def write(self, rep: bytes):
        n = self.dev.write(rep)
        if n < 0:
            raise IOError(f"HID write failed: {self.dev.error()}")

    def read(self, timeout_s: float) -> bytes | None:
        data = self.dev.read(512, int(timeout_s * 1000))
        return bytes(data) if data else None

    def close(self):
        self.dev.close()


def open_device(args) -> Device:
    devs = find_interfaces(args.vid, args.pid, args.usage_page)
    if not devs:
        sys.exit(f"No HID interface {args.vid:04X}:{args.pid:04X} usage page 0x{args.usage_page:04X} found.")
    if len(devs) > 1:
        print(f"note: {len(devs)} matching interfaces, using the first")
    return Device(devs[0]["path"], args.out_len)


# --------------------------------------------------------------------------- read-only flash dump
# Only our safe-shell firmware implements these (firmware/src/dump.h). What the stock firmware does with
# unknown commands is unknown, so the tool refuses unless the device identifies as the safe shell.
DUMP_INFO, DUMP_READ_INT, DUMP_READ_EXT = 0x10, 0x11, 0x12
SAFE_SHELL_PRODUCT = "M87 safe shell"


def require_safe_shell(args):
    devs = find_interfaces(args.vid, args.pid, args.usage_page)
    if not devs:
        sys.exit("keyboard not found (is it plugged in, in USB mode?)")
    product = devs[0].get("product_string") or ""
    if not product.startswith(SAFE_SHELL_PRODUCT):
        sys.exit(f"refusing: the keyboard runs {product!r}, not our safe shell. The dump commands only exist in "
                 f"firmware/ (flash build/fw/m87fw_ota.bin first, `restore` afterwards).")


def dump_info(dev, out_len=DEFAULT_OUT_LEN, timeout_s=3.0) -> dict:
    dev.write(_report(bytes([DUMP_INFO, 0, 0]), out_len))
    end = time.time() + timeout_s
    while time.time() < end:
        r = dev.read(0.5)
        if r and r[0] == REPORT_ID and r[1] == DUMP_INFO:
            p = r[4:4 + r[2]]
            return {"proto": p[0], "int_mid": struct.unpack_from("<I", p, 1)[0],
                    "int_size": struct.unpack_from("<I", p, 5)[0], "ext_jedec": bytes(p[9:12]),
                    "ext_rems": bytes(p[12:14])}
    raise TimeoutError("no INFO reply")


def dump_read(dev, cmd: int, addr: int, length: int, out_len=DEFAULT_OUT_LEN, timeout_s=3.0) -> bytes:
    """One read request; verifies consecutive addresses and the device's CRC-32 of the whole range."""
    dev.write(_report(bytes([cmd, 8, 0]) + struct.pack("<II", addr, length), out_len))
    out, expect = bytearray(), addr
    while True:
        r = dev.read(timeout_s)
        if r is None:
            raise TimeoutError(f"no data at 0x{expect:06X}")
        if r[0] != REPORT_ID:
            continue
        if r[1] == cmd:
            n, a = r[2], struct.unpack_from("<I", r, 4)[0]
            if a != expect or n > 56:
                raise IOError(f"out of sequence: got 0x{a:06X} (+{n}), expected 0x{expect:06X}")
            out += r[8:8 + n]
            expect += n
        elif r[1] == cmd | 0x80:
            status, total, crc = r[4], struct.unpack_from("<I", r, 5)[0], struct.unpack_from("<I", r, 9)[0]
            if status:
                raise IOError(f"device error {status} at 0x{addr:06X}")
            if total != length or len(out) != length or zlib.crc32(out) != crc:
                raise IOError(f"CRC/length mismatch for 0x{addr:06X}+0x{length:X}")
            return bytes(out)


def dump_range(dev, cmd, addr, length, chunk=0x10000, out_len=DEFAULT_OUT_LEN, progress=None, retries=3) -> bytes:
    data = bytearray()
    for off in range(0, length, chunk):
        n = min(chunk, length - off)
        for attempt in range(retries):
            try:
                data += dump_read(dev, cmd, addr + off, n, out_len)
                break
            except (IOError, TimeoutError) as e:
                if attempt == retries - 1:
                    raise
                print(f"\n  retry 0x{addr + off:06X}: {e}")
                while dev.read(0.2):          # drain leftovers of the failed request
                    pass
        if progress:
            progress(off + n, length)
    return bytes(data)


def run_ota(dev, reports: list[bytes], timeout_s: float = 3.0, progress=None) -> int:
    """
    Vendor-tool flow control: send a report, then wait for ANY input report before sending the next.
    Returns the device status byte (0 = success).
    """
    total = len(reports)
    for i, rep in enumerate(reports):
        dev.write(rep)
        if progress:
            progress(i + 1, total)
        while True:
            r = dev.read(timeout_s)
            if r is None:
                raise TimeoutError(f"no reply from device after report {i + 1}/{total}")
            kind = parse_input(r)
            if kind[0] == "result":
                if kind[1] != 0 or i == total - 1:
                    return kind[1]
                # success result before the end report: unexpected but harmless, keep going
            break
    # end report sent and acked, but the result might come in a separate report
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        r = dev.read(deadline - time.time())
        if r and parse_input(r)[0] == "result":
            return parse_input(r)[1]
    raise TimeoutError("no OTA result report after end command")


# --------------------------------------------------------------------------- CLI

def _load(path):
    with open(path, "rb") as f:
        return f.read()


def cmd_check(args):
    img = _load(args.file)
    info = inspect_image(img)
    print(f"size field : 0x{info.size:X} ({info.size})   file: {info.file_size}")
    print(f"version    : 0x{info.version:X}")
    print(f"crc stored : 0x{info.crc_stored:08X}   computed: 0x{info.crc_calc:08X}")
    print(f"magic      : {'ok' if info.magic_ok else 'MISSING'}")
    print(f"sha256     : {sha256(img)}{'  (ORIGINAL STOCK FIRMWARE)' if is_stock(img) else ''}")
    for p in info.problems:
        print("PROBLEM:", p)
    risks = recovery_problems(img)
    for p in risks:
        print("RECOVERY RISK:", p)
    return 1 if info.problems or risks else 0


def cmd_fixcrc(args):
    out = fix_image(_load(args.file), args.append)
    with open(args.out, "wb") as f:
        f.write(out)
    print(f"wrote {args.out}: size 0x{len(out):X}, crc 0x{struct.unpack_from('<I', out, len(out) - 4)[0]:08X}")


def cmd_list(args):
    for d in _hid().enumerate(args.vid, args.pid):
        mark = "*" if d.get("usage_page") == args.usage_page else " "
        print(f"{mark} usage_page=0x{d.get('usage_page', 0):04X} usage=0x{d.get('usage', 0):04X} "
              f"iface={d.get('interface_number')} {d.get('product_string')!r}")


def query_version(args, wait_s: float = 2.0):
    """Ask the running firmware for (version, CRC of the running image). Retries until wait_s, else None."""
    deadline = time.time() + wait_s
    while True:
        try:
            if find_interfaces(args.vid, args.pid, args.usage_page):
                try:
                    dev = open_device(args)
                except SystemExit:      # vanished between enumerate and open (re-enumerating): retry
                    dev = None
            else:
                dev = None
            if dev is not None:
                try:
                    dev.write(version_report(args.out_len))
                    end = time.time() + 1.0
                    while time.time() < end:
                        r = dev.read(0.3)
                        if r and parse_input(r)[0] == "version":
                            return parse_input(r)[1:]
                finally:
                    dev.close()
        except (IOError, OSError):
            pass  # device re-enumerating after reboot
        if time.time() >= deadline:
            return None
        time.sleep(0.5)


def cmd_version(args):
    v = query_version(args)
    if v is None:
        print("no version reply")
        return 1
    ver, crc = v
    print(f"version 0x{ver:X}  crc 0x{crc:08X}{'  (original stock firmware)' if crc == STOCK_CRC else ''}")
    return 0


def cmd_flash_info(args):
    require_safe_shell(args)
    dev = open_device(args)
    try:
        i = dump_info(dev, args.out_len)
    finally:
        dev.close()
    print(f"internal flash : MID 0x{i['int_mid']:06X}, {i['int_size'] // 1024} KB")
    j = i["ext_jedec"]
    print(f"external flash : JEDEC {j.hex(' ')}"
          f"{f' = {1 << j[2] >> 20} MB' if j[0] not in (0, 0xFF) and 0x13 <= j[2] <= 0x19 else ' (not detected)'}"
          f", REMS {i['ext_rems'].hex(' ')}")
    return 0


def cmd_dump_flash(args):
    require_safe_shell(args)
    dev = open_device(args)
    t0 = time.time()
    try:
        info = dump_info(dev, args.out_len)
        if args.target == "internal":
            cmd, size = DUMP_READ_INT, info["int_size"]
        else:
            j = info["ext_jedec"]
            if j[0] in (0, 0xFF) or not 0x13 <= j[2] <= 0x19:
                sys.exit(f"external flash not detected (JEDEC {j.hex(' ')})")
            cmd, size = DUMP_READ_EXT, 1 << j[2]
        length = args.length if args.length else size - args.addr
        print(f"reading {args.target} flash 0x{args.addr:06X}..0x{args.addr + length - 1:06X} ({length} bytes)")

        def prog(done, total):
            rate = done / max(time.time() - t0, 1e-6) / 1024
            print(f"\r{done * 100 // total:3d}%  {done // 1024} KB  {rate:.0f} KB/s", end="", flush=True)
        data = dump_range(dev, cmd, args.addr, length, out_len=args.out_len, progress=prog)
    finally:
        dev.close()
    with open(args.out, "wb") as f:
        f.write(data)
    print(f"\nwrote {args.out}: {len(data)} bytes in {time.time() - t0:.0f}s, sha256 {sha256(data)}")
    return 0


def cmd_extract_stock(args):
    exe = _load(args.exe)
    if sha256(exe) != VENDOR_EXE_SHA256:
        print("note: this updater .exe differs from the known v1.0.0.7 build; searching anyway")
    img = extract_stock_from_exe(exe)
    with open(args.out, "wb") as f:
        f.write(img)
    print(f"wrote {args.out}: {len(img)} bytes, sha256 matches the pinned stock image")
    return 0


def cmd_dump(args):
    reports = build_ota_reports(_load(args.file), args.out_len)
    for i, rep in enumerate(reports):
        if args.limit and args.limit <= i < len(reports) - 1:
            continue
        print(f"{i:5d}: {rep.hex(' ')}")


UNSAFE_PHRASE = "I have an SWire programmer"


def flash_image(args, img: bytes, label: str) -> int:
    info = inspect_image(img)
    if info.problems:
        for p in info.problems:
            print("PROBLEM:", p)
        if not args.force:
            sys.exit("refusing to flash (integrity problem; --force overrides this check only)")
    risks = recovery_problems(img)
    if risks:
        for p in risks:
            print("RECOVERY RISK:", p)
        print("Without a working OTA server in the new firmware, the only way back is the SWire debug pin.")
        if not args.unsafe_no_recovery:
            sys.exit("refusing to flash: use the stock image, or build in the OTA server + marker")
        if input(f"type '{UNSAFE_PHRASE}' to continue: ").strip() != UNSAFE_PHRASE:
            sys.exit("aborted")

    before = query_version(args)
    if before is None:
        sys.exit("the keyboard's OTA interface doesn't answer; not flashing (is it in USB mode and plugged in?)")
    print(f"running now : version 0x{before[0]:X}, crc 0x{before[1]:08X}"
          f"{'  (original stock)' if before[1] == STOCK_CRC else ''}")

    reports = build_ota_reports(img, args.out_len)
    print(f"{label}: {len(img)} bytes, {len(reports)} reports, crc 0x{info.crc_stored:08X}")
    if not args.yes and input("type 'flash' to continue: ").strip() != "flash":
        sys.exit("aborted")
    dev = open_device(args)
    t0 = time.time()

    def prog(i, n):
        if i % 50 == 0 or i == n:
            print(f"\r{i * 100 // n:3d}%  ({i}/{n})", end="", flush=True)
    try:
        status = run_ota(dev, reports, args.timeout, prog)
    finally:
        dev.close()
    print(f"\ntransfer finished in {time.time() - t0:.1f}s, device status {status}: {'OK' if status == 0 else 'FAIL'}")
    if status != 0:
        print("The device rejected the image. The previous firmware stays active (the new bank never gets its boot flag).")
        return 2

    print(f"waiting up to {args.reboot_wait:.0f}s for the new firmware to answer on the OTA interface...")
    # The keyboard reboots shortly AFTER reporting success, so the first answer may still come from the
    # old firmware: keep asking until the new image's CRC answers or the time is up.
    deadline = time.time() + args.reboot_wait
    after = None
    while True:
        after = query_version(args, max(0.0, deadline - time.time()))
        if after is not None and after[1] == info.crc_stored:
            break
        if time.time() >= deadline:
            break
        time.sleep(0.5)
    if after is None:
        print("WARNING: the new firmware doesn't answer on the OTA interface.")
        print("  Replug the keyboard (USB mode) and run `version`. If it still doesn't answer, see RECOVERY.md.")
        return 3
    print(f"running now : version 0x{after[0]:X}, crc 0x{after[1]:08X}")
    if after[0] & SELFTEST_FAILED_BIT:
        print("WARNING: the new firmware reports that its flash-write self-test FAILED, so it may not be able to")
        print("  install another image. Run `restore` NOW while it still answers, and see RECOVERY.md.")
        return 5
    if after[1] != info.crc_stored:
        print("WARNING: the running image CRC doesn't match what was flashed (old firmware still active?)")
        return 4
    print("verified: the new image is running and its OTA interface answers, so it can be flashed back.")
    return 0


def cmd_flash(args):
    return flash_image(args, _load(args.file), args.file)


def cmd_restore(args):
    img = extract_stock_from_exe(_load(args.from_exe)) if args.from_exe else load_stock()
    print("restoring the ORIGINAL firmware (sha256 verified)")
    return flash_image(args, img, "stock firmware")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--vid", type=lambda s: int(s, 16), default=VID)
    ap.add_argument("--pid", type=lambda s: int(s, 16), default=PID)
    ap.add_argument("--usage-page", type=lambda s: int(s, 16), default=USAGE_PAGE)
    ap.add_argument("--out-len", type=int, default=DEFAULT_OUT_LEN,
                    help="output report length incl. report id (vendor tool uses the device's value)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("check"); p.add_argument("file"); p.set_defaults(fn=cmd_check)
    p = sub.add_parser("fixcrc"); p.add_argument("file"); p.add_argument("out")
    p.add_argument("--append", action="store_true", help="append a CRC word instead of overwriting the last 4 bytes")
    p.set_defaults(fn=cmd_fixcrc)
    p = sub.add_parser("list"); p.set_defaults(fn=cmd_list)
    p = sub.add_parser("version"); p.set_defaults(fn=cmd_version)
    p = sub.add_parser("dump-packets"); p.add_argument("file")
    p.add_argument("--limit", type=int, default=0, help="only print the first N reports and the last one")
    p.set_defaults(fn=cmd_dump)
    p = sub.add_parser("flash-info", help="(safe shell only) flash chip IDs and sizes")
    p.set_defaults(fn=cmd_flash_info)
    p = sub.add_parser("dump", help="(safe shell only) read internal or external flash to a file, read-only")
    p.add_argument("target", choices=["internal", "external"]); p.add_argument("out")
    p.add_argument("--addr", type=lambda s: int(s, 0), default=0)
    p.add_argument("--length", type=lambda s: int(s, 0), default=0, help="default: to the end of the chip")
    p.set_defaults(fn=cmd_dump_flash)
    p = sub.add_parser("extract-stock"); p.add_argument("exe"); p.add_argument("out")
    p.set_defaults(fn=cmd_extract_stock)
    for name, fn in (("flash", cmd_flash), ("restore", cmd_restore)):
        p = sub.add_parser(name)
        if name == "flash":
            p.add_argument("file")
            p.add_argument("--unsafe-no-recovery", action="store_true",
                           help="allow an image without the OTA marker (also needs a typed confirmation)")
        else:
            p.add_argument("--from-exe", help="take the stock image from the vendor updater instead of stock/")
            p.set_defaults(unsafe_no_recovery=False)
        p.add_argument("--force", action="store_true", help="ignore image integrity problems (never the recovery check)")
        p.add_argument("--yes", action="store_true", help="skip the 'type flash' prompt")
        p.add_argument("--timeout", type=float, default=3.0)
        p.add_argument("--reboot-wait", type=float, default=20.0)
        p.set_defaults(fn=fn)
    args = ap.parse_args(argv)
    return args.fn(args) or 0


if __name__ == "__main__":
    sys.exit(main())
