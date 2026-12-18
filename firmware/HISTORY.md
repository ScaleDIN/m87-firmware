# M87 firmware: build notes up to v0.8

What the top of firmware/README.md said about each build while it was being made (2026-11-26 to 11-27): which
image was on the keyboard, how it was flashed and what was measured. Newest first. For what the firmware does now,
see [README.md](README.md).

**v0.8 on the keyboard (2026-11-27), CRC `0x6F3D750E`, 72 KB** (flashed twice, both banks): **font pack**: the
screen fonts' pixels (139 KB) moved out of the image into internal flash 0xB0000-0xDFFFF (`src/font_pack.h`, RECOVERY.md
exception), installed from the Screen card or `tools/m87fontpack.py` (11 s). Image 208 KB -> 72 KB, room for
Bluetooth (docs/WIRELESS_PLAN.md). Where 0xB0000 shows in memory depends on the boot bank: measured, bank 0 and bank 1
both see it unshifted at 0x200B0000; the firmware tries the candidates and keeps the one matching a direct read + CRC.
Before that, `0x697A2C47` (flashed from `0x271D522B`; that build's updater proven):
**VIA (usevia.app)**: USB interface 4 (raw HID, usage page 0xFF60, EP7 IN / EP6 OUT; those two endpoints start
isochronous on the B91 and are switched to interrupt), VIA protocol 12, keymap / lighting / key tester, definition
`webui/via/m87-via.json`. Checked on the keyboard: protocol 0x000C, 2 layers, Esc 0x0029, Fn = MO(1) 0x5221,
bootloader jump ignored. Also: screen animations INFO (0x39) for the page's Load from keyboard.
Before that, `0xDC740C74`: screen animations installable (protocol 11): the two animations and the boot animation, from GIFs or
AI code on the settings page or `tools/m87anim.py`, with "ANIMATION k/n" and a bar on the screen meanwhile. Measured:
50 boot frames in 87 s (1.7 s per frame, streamed writes, every frame CRC-checked; answered writes took 3 s).
On the keyboard now: bongo cat (34 frames) + frieren (35) as animations 1 / 2, the MASH icon (50) as boot animation.
Before that, `0xD031F742`: presets keep their custom scene (protocol 10, preset record version 4, 41-byte slots).
Checked on the keyboard: a preset with effect 7 / scene 2, Fn+PgUp -> effect 7, scene 2; then deleted, settings back.
Before that, `0x15F0D7E4`: cheaper idle RGB passes. rgb_task (and the PSPI busy check) in RAM, no library memcmp /
copies on its path, key presses handed to the lighting once per ms instead of every loop pass. Lights off: RGB block
13.0 -> 6.3 us per pass (10.1 -> 6.3 % CPU), loop 128 -> 100 us. Example scene: RGB 13.1 -> 9.4 %, longest step
823 us, loop 132 -> 106 us. (What is left per pass is likely flash fetches of the main loop itself.)
Before that, `0xE463C85F`: faster scene frames. Every per-frame RGB function in RAM (`.ram_code`); each LED skips the
layers under its topmost opaque one; per-LED fade worked out when a scene loads. The page's 6-layer example scene,
live in slot 4 (not saved), same probe both builds: longest RGB step **1417 -> 865 us**, loop 177 -> 132 us, 50 fps.
(The RGB total, 8.7 -> 13.1 %, is mostly a fixed ~13 us the RGB block costs on every main-loop pass even with the
lights off; a faster loop makes more passes.)
Before that, `0xCEA80299`: custom scenes (effect 7, protocol 9). Settings, presets and record #28 kept.
Before that, `0x249827F8`: 1088-byte settings, second RGB block, presets v2, LCD pop-up; the old record stays until the
next save. Wave running: loop 147 us, lcd_max 850 us, longest RGB frame 804 us, RGB 5.6 %, 50 fps.
Earlier v0.8 builds: `0x69579EA1` (effects 2-6, chase, presets v1; effect frames 726-902 us), `0x493B6CF6` (table
encoder in RAM; breathe frame 467 us). See README.md, "RGB lighting".
v0.7.1 (`0xD1E3B17D`, d887bfd): faster status-page layout (binary-search glyphs, widest digit stored per font,
rows skip texts they don't reach; longest screen step 1.4 ms -> 0.85 ms on the keyboard), Nixie without the glow.

**v0.7 on the keyboard (2026-11-27), CRC `0x03FA50FA`, 224 KB** (of the 256 KB bank). See README.md, "Status pages".
Flashed in three steps from v0.6.2: `0x96613A64` (first build: clock chip answers and keeps time; longest screen step
3.4 ms), `0x82C5E655` (1 row per step: 1.1 ms), `0x4B1E4A7D` (Nixie font, fixed-width numbers, round 6 / 8 / 9
redrawn: 1.3 ms), `0x03FA50FA` (all-digit dates in the digit-only fonts: 1.4 ms). Each was flashed from the one
before, so every build's updater is proven (the last one's once the next build is flashed from it).
Host tests pass (keyboard 26, settings 27, LCD 26, clock 8, OTA 25). Page-vs-firmware parity was 80/80 for the first
build; not re-run in a browser for the Nixie build (`check_parity.py` now includes family 4).

**v0.6.2 on the keyboard (2026-11-27), CRC `0xFD84A478`.** Flashed from v0.6.1 (657 reports, 4.7 s, status 0),
self-test clean, four interfaces; matrix read 191 us + debounce 32 us per scan with the animation running. Debounce "eager on press": a press is sent on the first scan
that sees it (~1 ms instead of 5), then that key's input is ignored for 5 scans (contact bounce); releases still
need 5 open scans in a row. Host tests cover bounce at press, short taps, fast repeats and every key's latency.
Fast typing, double taps and auto-repeat checked by hand: all work.

**v0.6.1 on the keyboard (2026-11-27), CRC `0x61116BEB`.** Slimmer key scan: the scan reads the GPIO
output / output-enable registers once, then writes whole ports (kb_scan.c `put_out` / `put_oe`): 139 register
accesses per scan instead of ~360. Measured with the timing command (now with `scan_us` / `core_us`): reading the
matrix **183 us** + debounce 21 us per 1 ms scan (v0.6: ~440 us estimated; the whole key task, polling included,
was 756 us). Register accesses, not CPU speed, set the scan time: v0.6's 2x clock didn't change it. Flashed from
v0.6 (655 reports, 4.7 s, status 0), self-test clean, four interfaces. Typing, Fn, knob and the Key test
card checked by hand: all work.

**v0.6 on the keyboard (2026-11-27), CRC `0xAF53362A`.** See README.md, "Clocks and n-key rollover".
Stock's clocks (2x faster screen) and n-key rollover. Flashed from v0.5 (636 reports, 5.0 s, status 0), boot
self-test clean (version 0x0); Windows enumerated all four interfaces (OTA, boot keyboard, consumer, NKRO keyboard).
Then flashed again *from v0.6* (5.0 s, status 0), which proves its updater under the new clocks. No stock round
trip: the OTA code is unchanged, so the user chose the shorter proof. Typing, NKRO and frame rate: not yet checked.

**v0.5 on the keyboard (2026-11-27), CRC `0x1217B3AB`.** See README.md, "LCD". The first v0.5
(`0x97DC1251`, flashed from v0.4.1) worked but redrew slowly (4.6 fps). A measurement build (`0xB3450CB7`)
showed why. The current build moves whole frames by DMA: 10 fps, 11.2 fps at most.

**v0.4.1 on the keyboard (2026-11-26).** v0.4 was flashed from stock (489 reports, 4.1 s, status 0); the
settings protocol was checked read-only from Python (defaults matched the generated table byte for byte), then
the page was used by hand on the real keyboard in Chrome/Edge: connect, remap, save (records 1-4), reset.
Logging the consumer reports showed the knob sent **two presses per click** (it makes a full quadrature cycle per
click; stock does the same); v0.4.1 counts one per click, flashed *from* v0.4 (490 reports, 3.8 s, status 0,
CRC `0xE591EC7E`), and a second log showed one press per click. The build stays on the keyboard (the user has a
second keyboard for daily use), so v0.4's updater is proven by having installed v0.4.1.

v0.3 (keyboard without settings) was verified on 2026-11-26: Flashed from stock (437 reports, 3.7 s, status 0) and
enumerated as "M87 safe shell keyboard" (bcdDevice 3.00) with three interfaces: OTA (0xFFEF), boot keyboard and
consumer control. Windows loaded the keyboard and consumer-control drivers. Typing, Fn combos, the knob and
Esc safe mode were tested by hand and worked; `version` and `flash-info` still answered. Then **stock was restored through
our updater** (2,998 reports, 25.4 s, status 0, CRC `0xE8EEF457`).

v0.2 (safe shell only) was verified the same way earlier that day: own CRC `0x0971D4A9`, self-test passed,
restore to stock OK.

