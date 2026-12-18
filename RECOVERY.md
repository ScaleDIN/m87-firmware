# Getting back to the original firmware

**Rule for this project: we only ever flash an image that can itself flash the original back.**

## How updates work on this keyboard (from the stock firmware, statically)
- Internal flash has **two firmware banks: 0x00000 and 0x40000**. At boot the firmware reads the boot-address
  register (0x80140104) to see which bank it runs from, and sets its OTA target to the *other* bank
  (@ 0x2001669C; defaults at retention 0xAF8 = 0, 0xAFC = 0x40000).
- The update is written into the inactive bank **with its `KNLT` boot flag blanked to 0xFF** (@ 0x20016CCC).
  Every block is read back and compared.
- Only after the last block does the commit step (@ 0x2001E5C0) re-check the header, write the flag into
  the new bank, write 0x00 over the old bank's flag, and reboot.
- So an interrupted, corrupted or rejected update **can't brick it**: the old firmware stays the bootable one.
- **There's no separate bootloader.** The USB updater (HID usage page 0xFFEF) lives inside the running
  application. Whatever firmware is running is the only thing that can install the next one over USB.

That last point is the whole risk. A custom firmware that boots fine but lacks a working OTA server, or that
writes into the bank it's running from, removes the USB way back.

## Three independent ways back to stock (all over USB, no case opening)
1. `python flasher/m87flash.py restore`: flashes `flasher/stock/m87_stock_fw.bin`, but only if its SHA-256 matches
   the pinned value. Afterwards it asks the keyboard for the running image's CRC and requires 0xE8EEF457.
2. `python flasher/m87flash.py restore --from-exe "flasher/stock/M87 Firmware Update.exe"`: same, with the image
   re-extracted from the vendor updater (in case the .bin copy is lost).
3. The vendor tool itself, `M87 Firmware Update.exe` (backed up read-only in `flasher/stock/`, SHA-256 in
   `SHA256SUMS`). Click **Start**: it flashes its built-in stock image with the same protocol.

All three need the *currently running* firmware to answer on the 0xFFEF interface. Stock does, and any image we
build must too (rules below).

Backups (read-only): `flasher/stock/m87_stock_fw.bin`, `flasher/stock/M87 Firmware Update.exe`, plus the
original `M87 Firmware Update.exe` in the project root and `extracted/stock_fw.bin`.
Stock image SHA-256 `5c5cfe000dd20cd2a5e39def7d01fec659d1c88cc82565a62c4e29e8a8ddebd2`, 143,764 bytes, CRC 0xE8EEF457.

## Guards built into the flasher
- `flash` accepts the pinned stock image, or an image that contains **both** the OTA HID descriptor
  (`06 EF FF 09 00 A1 01 85 05`) **and** the marker string `M87-OTA-SAFE-v1`. Anything else is refused
  before a single byte is sent.
- `--force` only skips image-integrity checks, never the recovery check. Overriding the recovery check needs
  `--unsafe-no-recovery` **and** typing "I have an SWire programmer".
- It won't start unless the running firmware answers a version query on the OTA interface.
- After every flash it waits for the keyboard to come back and checks that the **new** firmware answers on the
  OTA interface with the expected CRC. If it doesn't answer, it says so loudly (exit code 3).
- Covered by `flasher/test_m87flash.py` (19 offline tests, including flash custom → restore stock round-trips).

## Rules every custom firmware must follow
1. **Keep the OTA server, byte-compatible with stock**: same VID/PID (320F:5055), HID interface on usage page
   0xFFEF with report ID 5 and 63-byte reports, same commands and replies (`FIRMWARE_NOTES.md`). The vendor
   tool and `restore` must both work against it.
2. **Same bank rule**: read 0x80140104 at boot and only ever write the *other* bank. Blank the new image's
   flag during transfer, verify, then flag the new bank and clear the old one, exactly like stock.
3. **Start the OTA server first**, before LCD, RGB, radio or anything that could hang or crash. Also add a
   **safe mode**: holding a key at plug-in (planned: Esc) runs only USB + OTA, so a buggy feature can't block recovery.
4. Embed `M87-OTA-SAFE-v1` in the image only when 1–3 are implemented. The marker is a promise the flasher checks.
5. **Don't touch the stock data areas**: internal flash from 0x80000 up (stock keymaps/config at
   0x82000–0x8A000, pairing data at 0x8B000) and the external SPI flash (LCD images). Restoring stock must find
   its data where it left it. (If stock config ever looks wrong after a restore, hold Fn+Esc for its factory reset.)
   **One exception (approved 2026-11-26):** our keyboard settings may use **0xE0000–0xE1FFF** (two 4 KB sectors),
   which the stock firmware never erases, writes or reads (re/flash_writes.md). Only `kb_cfg` writes there, behind
   two guards (kb_cfg's sector choice and hal_b91.c `cfg_allowed`), and only when the user saves settings.
   **Extended (approved 2026-11-27):** RGB presets use the next two sectors, **0xE2000–0xE3FFF**, the same way:
   only `rgb_preset` writes there, behind its own guard (hal_b91.c `pre_allowed`), and only when the user saves or
   deletes a preset. Same range stock never touches (0x8C000–0xF9FFF, blank in the backup).
   v0.5 (screen) only **reads** stock data: the external flash (pictures) and stock's screen config record at
   0x83000 (frame counts, delay; never written).
   **Font pack (approved 2026-11-27):** the screen fonts' pixels (~139 KB, `lcd_font_pack.bin`) live at
   **0xB0000–0xDFFFF**, in the same never-touched range, written only by `font_pack.c` behind its own guard
   (hal_b91.c `font_allowed`) when the user installs the pack. A missing or damaged pack only means no text on
   the screen; stock ignores the area.
   **Bluetooth (approved 2026-11-27), Bluetooth builds only (`M87_BLE`):** **0xF4000–0xF7FFF**, same never-touched
   range: 0xF4000–0xF5FFF the BLE stack's bonding keys (its normal area 0xF4000 and its backup 0xF5000: the stack
   uses twice the size it is given, so it gets 4 KB), 0xF6000 our host-slot table (ble_kb.c, record version 2; a
   keyboard without a v2 record erases these three sectors once), 0xF7000 the start-up log (ble_diag.c: one 16-byte
   record per boot, guard refusals at 0xF7800; read it with `m87flash.py dump internal out.bin --addr 0xF4000
   --length 0x4000`). Two guards keep the stack inside 0xF4000–0xF5FFF (ble_glue.c: its `flash_write_page` pointer
   and its `flash_prot_op_cb` hook, which lets range-less (0, 0) events through: the page writes after them are
   still checked); the slot table and the log write only their own sectors. Firmware updates and flash dumps
   are USB only: over Bluetooth the settings channel refuses OTA (0x02) and dumps (0x10–0x12), and the flasher
   skips the Bluetooth HID device. The stack only *reads* stock's MAC (0xFF000)
   and RF calibration (0xFE000); stock's own pairing data at 0x8B000 is never touched.
   **2.4 GHz pairing (approved 2026-12-09), Bluetooth builds only:** **0xE4000–0xE4FFF** (one sector in the
   never-touched range) holds our dongle pairing records (rf24.c, 32-byte records appended, newest last; the sector
   is erased when full). Written only when Fn+R pairs a new dongle, behind its own guard (hal_b91.c
   `pair_allowed`). Stock's pairing record at **0xFB000** stays read-only: our firmware reads ours first and falls
   back to stock's. After a restore, stock keeps using its own (older) pairing; Fn+R under stock pairs it again.
   **External flash exception (approved 2026-11-27):** installing screen animations erases / programs the stock
   **animation areas only: the boot animation, blocks 0x09–0x3A (0x090000–0x3AFFFF), and the two animations,
   blocks 0x3B–0x7F (0x3B0000–0x7FFFFF)**, in stock's own frame format, so stock still plays what is there. Two
   guards refuse anything below 0x090000 (blocks 0–8: icons, pictures, sprites): `lcd_bus_*` in lcd_core.c and the
   range checks in lcd_anim.c; there is no chip erase or status-register write. Counts and speeds go into small
   headers after each area's first frame (unused by stock), not stock's 0x83000 record. Before going back to stock,
   put the originals back (settings page "Factory animations…" / "Original boot animation…", or
   `tools/m87anim.py factory backups/external_1.bin [--boot]`); otherwise stock plays the new frames with its own
   counts (45 / 24, and always 50 boot frames), harmlessly.
6. Stay under 0x40000 bytes (one bank).
7. Test every new build on the bench before relying on it: flash it, then **immediately `restore` back to stock
   once**. Only keep a build that has completed that round-trip.

## Last resort (hardware, not planned)
If a running image ever stops answering on USB, the chip's ROM-level SWire debug interface plus a Telink
burning tool can still write flash directly. On B91 the SWS pin is **PA7** (on this board also the
connection-mode switch input). The B91 can also route **SWire through the USB D+ line** ("dp_through_swire"):
startup code turns it off, and `usb_set_pin(1)` turns it back on. Our firmware calls `usb_set_pin(1)`, so this
path stays reachable **through the USB connector**, with no case opening (it needs a Telink burning tool wired to D+).
Whether the stock firmware leaves it enabled is unknown. The rules above exist so we never need any of this.

## Safety features built into our firmware (firmware/README.md)
- Updater core shared with the host tests; writes only the inactive bank, with two independent address guards.
- Boot-time flash-write self-test on the inactive bank. A failure shows in the version reply (bit 31) and makes
  the flasher stop with "run restore now".
- Hardware watchdog kept on and fed, so a hang resets back into USB + updater.
- Never locks the flash, and doesn't use the SDK's `platform_init()`, which hangs before USB on an unknown flash ID.

## Verified on the keyboard (2026-11-26)
| test | result |
|---|---|
| read-only `version` | stock answered, CRC `0xE8EEF457` = pinned image |
| stock → stock `restore` | 2,998 reports, 24.7 s, status 0, stock answering afterwards |
| stock → safe shell (`firmware/`) | first try rejected **harmlessly** with status 11 (CRC trailer not 16-byte aligned, now fixed); second try status 0, shell enumerated, self-test passed |
| safe shell → stock `restore` | 25.4 s, status 0, stock CRC answering, stock's 4 interfaces back |

So all three "ways back" share a proven path: our flasher speaks the stock protocol, stock installs our firmware,
and our firmware installs stock again.

**Image rule learned on hardware:** the stock updater requires `size - 4` to be a multiple of 16 (the CRC must
start a fresh 16-byte block). It rejects other images with status 11 at the end of the upload, without flagging them.

Stock's startup writes 0x40 to register 0x100C01, i.e. it leaves **SWire-over-USB-D+ disabled**; our firmware enables it.
