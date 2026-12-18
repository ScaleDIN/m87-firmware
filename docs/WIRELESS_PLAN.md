# Wireless for the M87 custom firmware: findings and plan (2026-11-27)

> **Finished (2026-12-18).** Bluetooth and the 2.4 GHz dongle both work, Fn+R pairing included. This file is the plan and the bring-up log as written at the time: "not yet" and "open" below mean then, not now. What the firmware does today: [../firmware/README.md](../firmware/README.md) ("Bluetooth", "2.4 GHz dongle"); the dongle's protocol: [DONGLE_PROTOCOL.md](DONGLE_PROTOCOL.md).

Static analysis only (the stock image and our own build), nothing tried on the keyboard yet.

## What the stock firmware does (from earlier work and this survey)
- **Mode switch**: 3 positions on PA7 / PC1 (HARDWARE_MAP.md "Connection mode"): Bluetooth, 2.4 GHz, USB.
- **Bluetooth**: three host slots, each advertising under its own name, "M87 BT1" / "BT2" / "BT3" (strings at
  0x21660-0x21677; copied into the advertising data at 0x2000C384-0x2000C3DE). Fn+Q / W / E pick the host, holding
  the current one re-pairs. Pairing data lives in stock's record store at **internal 0x8B000** (stock data: we never
  write it, RECOVERY.md rule 5).
- **2.4 GHz**: Fn+R held pairs the USB dongle; Telink's proprietary 2.4 GHz link, packet format unknown.
- **Radio code**: the BLE stack is compiled in without names. Its radio-register code sits around 0x2001A000 and
  0x20001000-0x20006000 (busiest users of the baseband registers 0x80140800+), a copy of the hot paths in RAM.
- The VIA definition (M87-USB.JSON) names the same functions as custom keys: 2.4G MODE, Bluetooth 1-3, BATT STATUS.

## What we have to build with
- `tl_platform_sdk` (in third_party): the chip drivers including the low-level radio (`rf.h`: raw 2.4 GHz and
  BLE-format packets), but **no Bluetooth LE stack**.
- Telink's **tl_ble_sdk** (free, on GitHub: telink-semi/tl_ble_sdk) has the B91 BLE controller + host stack,
  pairing / bonding storage, and a HID keyboard sample (HID over GATT). That is the realistic route for Bluetooth.
  Not downloaded yet.

## The two hard constraints
1. **Space.** One firmware bank is 256 KB. Ours is ~208 KB: code ~62 KB, but **~130 KB are the screen fonts**
   (4 families x 3 sizes of glyph pixels). A BLE stack with HID is roughly 100-150 KB (to be measured). So the fonts
   must leave the image: either a font pack written once into unused internal flash (stock never touches
   0x8C000-0xF9FFF; we use 0xE0000-0xE3FFF), installed from the settings page like the animations, or fewer / packed
   fonts. RAM looks fine (ours: ~86 KB, 65 KB of it the screen buffer; the chip has 256 KB).
2. **Recovery.** Whatever the switch says, USB + the OTA updater must come up first whenever USB is plugged in, and
   the radio starts only after them; Esc safe mode never starts the radio; the watchdog stays on. A radio bug must not
   be able to block recovery (RECOVERY.md rules 1-3).

## Plan
1. **Bluetooth first, 2.4 GHz later (or never).** Bluetooth works with any computer or phone and the SDK does the hard
   parts. 2.4 GHz only makes sense if you use the dongle, and needs its protocol worked out from the stock image.
2. **Make room**: move the fonts out of the image (font pack in internal flash, new guarded area, approval needed),
   check the image with the BLE stack fits with margin.
3. **Bring-up, bench only**: tl_ble_sdk's keyboard sample merged into our firmware behind the mode switch: one host,
   advertising as "M87 BT1", HID over GATT with our keymap and media keys. USB / OTA untouched in USB position.
4. **Our own pairing store**: bonding keys in our own sectors (new guarded area, approval needed), never 0x8B000. Then
   three hosts (Fn+Q / W / E, hold to re-pair) as stock.
5. **Power**: battery voltage (ADC; pin from the stock image), charge state, sleep with any key to wake (stock drives
   all columns low before sleep), screen and LEDs off on battery after a while. Without this the battery won't last.
6. **Settings page**: wireless status (mode, host, battery), pairing controls.

## Decisions needed from you
- Download Telink's tl_ble_sdk (GitHub) into third_party?
- Do you use the 2.4 GHz dongle (is it worth reverse-engineering), or is Bluetooth enough?
- Font pack in unused internal flash (a new RECOVERY.md exception) to make room, or fewer fonts?

## Progress 2026-11-27 (build only, nothing flashed)

### Step 1, measured
- tl_ble_sdk `acl_peripheral_demo` (HID keyboard over GATT) builds with our toolchain (V5F GCC 7.4). Image 117 KB
  as shipped, 105 KB without its debug log / BLE OTA / LEDs. The BLE library itself is ~77 KB (38 KB flash code +
  39 KB RAM code/data), the rest is drivers and the demo.
- `liblt_B91.a` contains every object of the platform SDK's `libdriver.a` (rf, pm, plic, sys, pke...), so a BLE
  build links it *instead of* libdriver. The two SDKs' B91 driver sources are the same apart from trivia.
- **ABI**: our firmware was built with `-fpack-struct -fshort-enums` (platform SDK style); the BLE library without
  them, and with `-fshort-wchar`. BLE builds therefore drop the first two and add the third. Checked: every flash
  record and wire format keeps its layout (DWARF member offsets compared between both builds; settings, screen,
  glyphs, RGB layers/scenes identical, the rest go through byte helpers), the size checks still pass.

### Step 2, bench bring-up: built (`tools/build_fw.sh --ble`, CMake option `M87_BLE`, default OFF)
- `firmware/src/ble/`: `ble_kb.c` (stack init, one host, "M87 BT1", boot-style 6-key + consumer reports),
  `ble_att.c/.h` (the demo's GATT table: GAP, DIS with our USB VID/PID, HID, battery; **its SPP service and
  Telink BLE OTA removed**: USB stays the only updater), `ble_glue.c` (silent log stubs, flash guards).
- Linker: `firmware/link/m87_ble.link` = our `flash_boot.link` (image header / startup / OTA layout unchanged; the
  BLE SDK's startup file moves a header field from 0x22 to 0x24, so we don't use it) + the BLE library's two NOLOAD
  IRAM sections.
- main.c (all `#if M87_BLE`): calibration via the BLE SDK's copy of the same loader; the radio starts **last**, after
  USB, OTA, keys, screen and LEDs, only if not in safe mode and the switch reads Bluetooth (PA7 low, PC1 high; PA7
  is SWS, only its input is enabled). Keys go to the Bluetooth host while one is connected, else to USB as today.
  The watchdog is untouched: a radio hang resets into USB + OTA, then watchdog safe mode (no radio).
- Flash: the stack only *reads* stock's MAC (0xFF000) and RF calibration (0xFE000); we don't call the SDK's
  `blc_initMacAddress` (it would program 0xFF000 if blank). Bonding keys: `M87_BLE_SMP_ADDR` = 0xF4000-0xF7FFF
  (SDK default; empty in the stock dump). Two guards: the stack's `flash_write_page` pointer only programs inside
  that area, and its `flash_prot_op_cb` hook reboots if a write/erase outside it is ever announced.
- Size: **156 KB** image (default build 72 KB), 62 % of the 256 KB bank. IRAM ~53 KB of 128 KB. Default build is
  still byte-identical (CRC 0x6F3D750E).

### Step 3, three host slots: built
- "M87 BT1" / "BT2" / "BT3", one host connected at a time as stock. Each slot advertises from its own static random
  address (from stock's MAC, read only), so each host sees its own keyboard and reconnects only on its slot.
  A slot with a host is connectable but not discoverable; an empty slot (or one being re-paired) is discoverable.
- Fn+Q / W / E: switch slot (drops the current link). Hold the current slot's key 3 s: its host is forgotten and the
  slot pairs anew (bar on the screen while held). Screen pop-ups: "BT2 PAIRING / WAITING / CONNECTED".
  Without the radio (USB position) the keys show "BLUETOOTH OFF".
- Default keymap: Fn+Q/W/E = 0x7F01-0x7F03 (gen_keymap.py). **A keymap already saved on the keyboard keeps its old
  Fn+Q/W/E** (plain letters): set them to "Bluetooth host 1-3" on the settings page / VIA, or Fn+Esc 3 s resets all.
- Flash area split: 0xF4000-0xF5FFF the stack's bonding keys (up to 4), 0xF6000 our slot table (selected slot +
  each slot's host address, 32-byte records appended, CRC-checked), 0xF7000 spare.
- Known gap: a host that knows a paired slot's address could still connect and pair (it then replaces that slot's
  host). Stock's behaviour here is unknown; a whitelist with address resolution would close it.
- Images: Bluetooth 158 KB (CRC 0xF1647F68); default 72 KB (CRC 0x5E5BAAFA, changed only by the new Fn defaults).

### Before the first Bluetooth flash
1. **Approval needed**: internal flash 0xF4000-0xF7FFF as our bonding store + slot table (new RECOVERY.md rule-5 exception).
   Stock's used sectors above 0x8C000 are only 0xFB000, 0xFE000 (calibration) and 0xFF000 (MAC).
2. Then: flash with the switch on USB first (radio off: checks the new ABI/driver build alone, reflash from itself),
   then switch to Bluetooth, re-plug, pair "M87 BT1" with Windows.
Not done yet: power management (no sleep: battery drains as fast as USB mode),
the ~14 KB of BLE buffers that sit in the image as initialised data (can move to .bss).

## Progress 2026-11-28: Bluetooth works on the keyboard (CRC 0xDFFAD925)
Pairing with Windows, typing, reconnecting after a power cycle, the three slots, sleep and wake: all checked by the
user on battery. Every image kept the USB updater; every flash was verified (OTA answers), each build flashed from
the one before.

### What went wrong first, and how it was found
- **Start-up log** (`ble_diag.c`, 0xF7000): one record per boot (USB power, switch pins, watchdog / safe mode) with a
  byte per start-up step (radio, MCU, standby, pairing store, check, advertising, first loop, 1 s, 10 s), plus what
  the flash guard refused (0xF7800). Read over USB in USB position. Without it the symptoms (no screen on battery,
  "M87 BT1" coming and going, "BLUETOOTH OFF") pointed at the battery and the slide switch, both wrongly.
- **The stack uses twice the pairing area it is given** (normal + backup, `ble_flash.h`). Given 8 KB at 0xF4000 its
  backup was 0xF6000-0xF7FFF, our slot table. Once a slot record existed there, every Bluetooth boot announced
  "select pairing area 0xF6000-0xF8000" and the guard rebooted: a reboot loop (~180 boots logged). Now it gets 4 KB
  (areas 0xF4000 / 0xF5000); slot table record v2 makes old keyboards start the area over once.
- **"Save pairing info" (event 22) comes with the range (0, 0)**: the guard took it as outside and rebooted in the
  middle of every pairing. It now lets range-less events through (the page writes are still checked).
- **Report subscriptions after a reconnection**: a bonded host subscribes to the key / media reports once, at
  pairing, and doesn't again after reconnecting with the stored keys. They were RAM only, so after a power cycle
  Windows was "connected" but got no keys. Now restored on an encrypted reconnection (`ble_att_subscribe`).
- The slide switch is read once at boot, as stock, but also watched while running: a new position held 0.5 s
  restarts into that mode (not in the first 10 s after boot, not during an update / install / save).

### Like stock (static RE of 0x20011F98 / 0x2000CBB0 / 0x200144C0, 2026-11-28)
- **Key light**: the slot's key (Q / W / E) blinks blue over the lighting (or alone with it off): fast while
  pairing, slow while waiting for its host, off when connected (`rgb_indicator`).
- **Sleep** (`ble_sleep.c`), Bluetooth on battery only: no key for 60 s while not connected, 30 min while
  connected. Pins as stock (columns low + 100 k pull-down, decoder inputs pulled down, rows 1 M pull-up, switch / PC4
  10 k pull-up, backlight / LED supply pulled down), wake on rows, knob, switch and USB power, then deep sleep. Wake =
  reboot (the waking key isn't typed, as stock). The knob only counts as activity when pressed.
- Stock reboots on every slot change and on pairing; we switch live.

### Also new (settings protocol 13)
- **Mac mode**: kb_flags bit1, Fn+Tab or the page's "Computer: Windows / Mac". Alt and GUI swap (USB and Bluetooth).
- **Screen widgets** 11 Connection ("USB" / "BT1-3", lit / blinking with the state, optional state word) and 12 Win /
  Mac. C and the page's renderer match pixel for pixel (check_parity.py, 200 layouts).

### Still open
2.4 GHz dongle: **works since 2026-12-06** with the stored stock pairing (docs/DONGLE_PROTOCOL.md); sleep works as in
Bluetooth mode, NKRO too; pairing a new dongle (Fn+R) works since 2026-12-18. The other items from this list were done on 2026-12-06 (see the end of this
file); the BLE buffers stay as they are.

## Progress 2026-11-28 (v0.11): settings over Bluetooth, passkey, BtBridge (CRC 0xDD85D6D3)
Checked by the user on battery with Windows and BtBridge (the user's ESP32-S3 Bluetooth-to-USB bridge): pairing,
typing, re-pairing, the settings page over Bluetooth. Stock round trip done for this build (restore, then flashed
again from stock).
- **Settings over Bluetooth**: a third HID report, id 5 (usage page 0xFFEF, 63 bytes each way), in the report map and
  the GATT table, ATT MTU 72 (63 + report id + ATT header). Commands arrive in `vendor_rx` (ble_kb.c), are queued and
  run from the main loop (main.c `ble_commands`); the replies go back over Bluetooth through a hook in
  `usb_dev_send_in`. Over Bluetooth the OTA update (0x02) and the flash dumps (0x10-0x12) are refused; version (0x01)
  answers. Firmware updates stay USB only, and the flasher never picks the Bluetooth HID device (`_is_bluetooth`:
  Windows lists the paired keyboard with the same VID / PID / usage page).
- **Passkey entry** (IO capability keyboard only), as stock: a host that shows a 6-digit code gets "CODE 123---" on
  the screen; type the digits, Backspace, Enter. A host that can't show one still pairs with Just Works.
- **Report map**: the key array's Logical Maximum is now `26 F1 00`; the one-byte `25 F1` is -15 to a strict parser.
- **Service Changed**: the slot record keeps the GATT table version it was paired under (`GATT_DB_VER` 2, high
  nibble of the valid byte). A bonded host reconnecting with an older version, and every host right after a new
  pairing, gets a Service Changed indication (handles 0x0001-0xFFFF), and the keyboard drops the link 3 s later so
  the host's HID layer reads the table and the report map again. Each new pairing therefore ends with one quick
  reconnection.

### Why BtBridge typed nothing
It paired and got the key reports but read the report map as zeros (63 bytes, the settings report's size). Its
Bluedroid kept the GATT table from before the settings report was added, and the cache outlived "unpair": the old
report-map handle (36) is now the settings report's input value. A bridge reflash cleared the cache; the
Service Changed after pairing covers the next host with a stale cache. With the fresh table BtBridge also shows the
battery level, which is still a fixed 99 % (`my_batVal`; no ADC reading yet).

### Battery level (CRC 0xE2AA26A3)
`ble_batt.c` reads the battery as stock does (static RE of 0x20012500 and the ADC set-up at 0x8B44-0x8C78): ADC on
**GPIO PD1** against GND (analog 0xEB = 0xAF; not the internal VBAT channel, as HARDWARE_MAP.md said before), Vref
1.2 V, pre-scale 1/4, the flash / efuse calibration. Once a second: 8 codes, sorted, the middle 4 averaged, SDK
code-to-mV. Stock's range at the pin: 1510 mV = 0 %, 2035 mV = 100 % (likely a 1:2 divider from the cell);
readings <= 1200 mV are ignored. As stock, the level only rises with USB power (PE3) and only falls without it;
USB power + the charger's done output (PC0 low) for 3 readings = 100 % (PC0 gets a 1 M pull-up; stock's PC0 set-up
not checked). It feeds the BLE battery characteristic, notified on a change and once on every new link (Windows
caches the level and doesn't read it on reconnection). User checked: Windows and BtBridge show the same measured
level. Not checked yet: the drain over time, 100 % after a full charge. Bluetooth mode only; not on the screen.

### Settings page over Bluetooth
Chrome on Windows gets no product name for the Bluetooth HID device ("Unknown Device (320F:5055)"), so the page
accepts a device without our USB name if it answers the version command (0x01). The page also accepts settings
protocol 13 now (v0.10's protocol; the list stopped at 12, which refused USB connections to v0.10 too). "Load from
keyboard" (animations) is greyed out over Bluetooth: it needs the flash dump, which is USB only. Since 2026-12-18
installing animations (and the factory restore) is greyed out too: a frame is ~1,160 reports and Bluetooth carries
about one per connection interval, so a full set took tens of minutes. Possible later fixes: compressed frames
(helps USB too), asking for a 7.5 ms connection interval during the install, longer LL packets.

## Progress 2026-12-06 (v0.11): Bluetooth finished (keyboard runs 0x60AD9DB7)
Battery widget and the new standard page confirmed on the screen; the level reaches 100 % on a full charge.
- **Caps / Num / Scroll Lock over Bluetooth**: the keyboard and boot output reports have write callbacks
  (`leds_write`, ble_att.c); the LOCKS widget shows the paired host's state, cleared when the link ends. Checked by
  the user (Caps Lock on the screen and in the page preview).
- **Paired slots locked down** (instead of a radio whitelist): key reports, media keys and the settings channel go
  only to an encrypted link (`g_secure`, set at SMP security done); a slot that has a host refuses a new pairing
  (`GAP_EVT_SMP_PAIRING_BEGIN` -> link dropped; hold the slot's key 3 s to re-pair) and drops a link that hasn't
  encrypted with the stored keys within 10 s. Before, a device knowing a slot's address could connect without
  pairing and subscribe to the key reports.
- **0 % shutdown**, every switch position: 30 readings in a row (30 s) at or below stock's empty level (1510 mV at
  PD1), no USB power -> "BATTERY EMPTY" for 3 s, then deep sleep with only PE3 (USB power) armed
  (`ble_sleep_now(1)`); keys would only wake it into the same shutdown. Not seen on the keyboard yet (needs a flat
  battery); plugging the cable in always wakes it.
- **BLE buffers**: of the 14.7 KB `.retention_data`, about 13.4 KB is the SDK library's own state; ours is 1.3 KB.
  Moving ours to `.bss` would put the radio FIFOs in DLM for little gain, so they stay.
- **Live status, command 0x2D** (settings protocol 15): host LEDs, connection, battery, WPM, keys today; the settings
  page's screen preview draws them instead of demo values (USB and Bluetooth).
