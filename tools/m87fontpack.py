#!/usr/bin/env python3
"""
m87fontpack - install the screen font pack (firmware/src/lcd_font_pack.bin) at the keyboard's internal flash 0xB0000
(settings protocol 12, firmware/src/font_pack.h). The settings page's Screen card does the same.

  python tools/m87fontpack.py info
  python tools/m87fontpack.py install [pack.bin]

Requires hidapi (pip install hidapi).
"""
import os
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from m87anim import Kb  # noqa: E402  (the same HID access and safety checks)

PACK = os.path.join(HERE, "..", "firmware", "src", "lcd_font_pack.bin")


def info(kb):
    r = kb.cmd(0x3A)
    ok, need_len, need_crc, have_len, have_crc = r[1], *struct.unpack_from("<IIII", r, 2)
    print(f"installed and in use: {'yes' if ok else 'no'}; firmware needs {need_len} bytes, CRC 0x{need_crc:08X}; "
          f"flash has {have_len} bytes, CRC 0x{have_crc:08X}" +
          (f"; memory mapping {['offset taken off', 'offset as XOR', 'not remapped', 'offset added'][r[18]]}"
           if len(r) > 18 and r[18] < 4 else ""))
    return ok, need_len, need_crc


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("info", "install"):
        sys.exit(__doc__)
    kb = Kb()
    if kb.cmd(0x20)[0] < 12:
        sys.exit("the keyboard's firmware has no font pack (settings protocol 12 needed)")
    ok, need_len, need_crc = info(kb)
    if sys.argv[1] == "info":
        return
    data = open(sys.argv[2] if len(sys.argv) > 2 else PACK, "rb").read()
    if struct.unpack_from("<II", data, 8) != (need_len, need_crc):
        sys.exit("this pack is not the one the keyboard's firmware was built with")
    t0 = time.time()
    for sec in range((len(data) + 4095) // 4096):
        r = kb.cmd(0x3B, bytes([sec]), t=4.0)
        if r[0] != 0:
            sys.exit(f"erase {sec}: status {r[0]}")
    off = 0
    while off < len(data):
        n = min(56, 256 - (off & 255), len(data) - off)
        r = kb.cmd(0x3C, off.to_bytes(3, "little") + bytes([n]) + data[off:off + n])
        if r[0] != 0:
            sys.exit(f"write at {off}: status {r[0]}")
        off += n
        if off % 8192 < n:
            print(f"\r  {off * 100 // len(data)} %", end="", flush=True)
    r = kb.cmd(0x3D)
    print(f"\rdone in {time.time() - t0:.0f} s: {'in use' if r[1] else 'written, but it does not check out'}")


if __name__ == "__main__":
    main()
