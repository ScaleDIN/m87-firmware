# M87 keyboard – firmware updater analysis

Source: `M87 Firmware Update.exe` (.NET WinForms, internally `USB_OTA.exe` v1.0.0.7, Telink's
generic "mouse&keyboard usb ota" tool). Decompiled with ilspycmd → `extracted/updater_src/`.

## Hardware
- MCU: **Telink TLSR9511** (B91 family, RISC-V, BLE). The firmware contains the string `M87 BT1`.
- USB: **VID 0x320F, PID 0x5055**. The OTA interface is HID **Usage Page 0xFFEF**, report ID **5**.
  (The 248A:5B49 defaults in the form are Telink's demo values. They are overwritten at load
  from the embedded `param_128K` blob.)

## Embedded stock firmware
- Resource `code_2M`: 256-byte wrapper (0x56 padding, big-endian size at offset 48), then the image.
- Extracted image: `extracted/stock_fw.bin`, 143,764 bytes.
- Standard Telink B91 image layout:
  - `0x00` reset/jump vector
  - `0x02` u32 LE "version" (only displayed; 0 in stock)
  - `0x18` u32 LE total image size
  - `0x20` magic `KNLT`
  - last 4 bytes: Telink CRC32 = `~zlib.crc32(image[:-4]) & 0xFFFFFFFF` (verified against stock: 0xE8EEF457)
- **No signing or encryption.** `param` holds a 16-byte "enc_key" (placeholder 11 22 … FF 00),
  but the updater never uses it. The tool only rejects a CRC field of 0 or 0xFFFFFFFF.

## Flashing your own .bin with the stock tool
Menu **Debug Mode** → password `telink` → **show Debug surface** → **open bin** → **Start**.
The bin must have the header size at 0x18 and the CRC trailer described above (the Telink SDK
build output already does).

## OTA protocol (HID output reports via WriteFile, length = OutputReportByteLength)
Every report is `[0x05 report id][cmd][len][0x00][payload…]`, padded with 0xFF.

| Step | Host → device | Notes |
|---|---|---|
| Get version | `01 00 00` | Reply `05 01 08 00 <ver u32> <crc u32>` |
| OTA start | `02 02 00 01 FF` | |
| OTA data | `02 <len> 00` + up to 3 × `{idx u16 LE, 16 data bytes, crc16 LE}` | len = 20 × n. crc16 = Modbus (init 0xFFFF, poly 0xA001) over idx + data |
| OTA end | `02 06 00 02 FF <last_idx u16> <(-last_idx) u16>` | |
| Result | device → `05 02 03 00 06 FF <status>` | status 0 = success |

- Flow control: the host sends the next report only after it receives any input report from the device.
- Data stream = the image followed by 16 bytes of 0xFF, in 16-byte blocks indexed from 0.
- **Stock image rule (confirmed on hardware):** at the end the stock updater checks
  `last_block_index * 16 == size - 4` (handler @ 0x2001E5A8; size from header 0x18). So the image must be
  padded to 16 bytes *before* the 4-byte CRC trailer. Otherwise the result is **status 11** and nothing is
  committed. The stock image satisfies this (0x23194 − 4 = 16 × 0x2319). `m87flash.py fixcrc --append` pads accordingly.
- Verified on the keyboard: `version`, stock→stock restore, stock→custom, custom→stock (RECOVERY.md).

## Risks / plan
1. Telink B91 OTA normally writes to the inactive flash bank and switches only after the CRC
   checks out, so a corrupted upload should leave the old firmware in place. A *valid* image that
   boots but drops the 0xFFEF OTA handler (or breaks USB) leaves you with no USB update path.
   Recovery then needs a Telink SWire debugger (Burning EVK) on the SWS pin. Find the SWS/GND/VCC
   pads on the PCB before you flash anything experimental.
2. Toolchain: Telink B91 SDK + Telink RISC-V GCC (AndesTech V5 toolchain / Telink IoT Studio).
   Start from a B91 USB/BLE HID keyboard sample and port in the OTA handler described above.
3. Key matrix, display and pin map: recovered, see [HARDWARE_MAP.md](HARDWARE_MAP.md).

## Tools in this folder
- `flasher/m87flash.py`: standalone OTA flasher (`pip install hidapi`). Its reports are byte-identical
  to the vendor tool's (`flasher/test_m87flash.py`, which compares against a literal port of the C# loop).
  Commands: `check`, `fixcrc`, `list`, `version`, `dump-packets`, `flash`.
  Not yet run against real hardware. The 64-byte report length matches the firmware's HID report descriptor
  (usage page 0xFFEF, report ID 5, 63 data bytes in/out/feature; flash 0x20020869).
- `re/`: disassembly pipeline (capstone plus a custom Andes V5 decoder in `andes.py`), annotated listing
  `fw_ann.lst`, column emulation `emu_cols.py`, and keymap export `keymap_export.py`.
