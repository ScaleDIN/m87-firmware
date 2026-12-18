# M87 hardware map (recovered statically from stock firmware)

Source: `extracted/stock_fw.bin` only. Nothing was probed or run on the keyboard.
Tools and listings: `re/` (`fw_ann.lst` is the annotated disassembly; addresses below refer to it).
Pin notation follows the Telink B91 SDK: `0x0pq` = port p, bit mask q (PA=0, PB=1, PC=2, PD=3, PE=4).

Confidence: **confirmed** = read directly from the code path · **inferred** = strong circumstantial evidence.

## Memory layout (from cstartup @ 0x20000028)
| Region | Runtime addr | Flash source | Size |
|---|---|---|---|
| vectors | 0x00000000 | 0x20000190 | 0x158 |
| retention code | 0x00000178 | 0x200002E8 | 0xFC8 |
| ramcode (ILM) | 0x00001200 | 0x200012B0 | 0x9F04 |
| text (XIP) | 0x2000B1B4 | – | to 0x20022540 |
| .data (DLM) | 0x00080000 | 0x20022540 | 0xC4C |
| .bss | 0x00080C50 | – | to 0x928C8 |
gp = 0x80800, main = 0x81E8 (ILM), trap vector = 0xB000.

## Key matrix — 6 rows × 15 columns, scan @ ILM 0x313C (confirmed)
Columns are driven low one at a time. Rows are inputs with pull-ups, read active-low.
Rows are precharged high (briefly made outputs) before every column.

**Rows (sense)**, bit order of the per-column mask:
| row | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| pin | PE0 | PD2 | PD3 | PD4 | PD5 | PD6 |

**Columns (drive)**, via jump table @ 0x200200B4 (emulated per case in `re/emu_cols.py`):
| col | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| pin | PE4 | PE5 | PE6 | PE7 | PA0 | PB0 | PB1 | PB2 |

Columns 8–14 come from a **3-to-8 decoder (74HC138-style)** on PB5/PB4/PB3. Idle code = 111 (output 7 unused):
| col | 8 | 9 | 10 | 11 | 12 | 13 | 14 |
|---|---|---|---|---|---|---|---|
| PB5 PB4 PB3 | 101 | 011 | 000 | 100 | 010 | 110 | 001 |
| decoder Y (if PB3=A, PB5=C) | Y5 | Y3 | Y0 | Y4 | Y2 | Y6 | Y1 |
(Which PB pin is wired to A/B/C can't be seen from firmware. The codes are exact.)

**No ghosting (tested 2026-11-27):** holding W+A+S (corners of a row 2/3 × col 1/2 rectangle) and I+O+K
(decoder columns) on v0.5, the Key test card (raw debounced matrix, command 0x25) showed no fourth key (Q / L).
So the matrix has per-key diodes (or equivalent); stock's scan has no ghost blocking either. With v0.6's NKRO
every held key reaches the host, so no ghost-blocking code is needed.

Key index = `row*15 + col` (handler @ 0x20013818 steps by 15 per row, 8 rows). Debounce counters are at 0x81848 + col*8, and the column state bytes are at 0x81BAC.

**Virtual rows**
- Row 6, col 14 (index 104): **PC4**, read directly while column 14 is scanned, active-low, 10-unit debounce. It goes through the normal key handler, but in the stock firmware it has **no keycode in any of the 6 stored layers, no LED and no Fn combo**, so it's a dead slot (confirmed). Most likely a footprint for an extra switch on another PCB variant. It isn't the Fn key: Fn is a normal matrix key (R5C10 = row PD6 × decoder output 0).
- Row 7, cols 0/1 (index 105/106): **rotary encoder** steps, keycodes 0xAA / 0xA9 (confirmed, @ 0x20014584).

## Keymap (confirmed)
Big-endian u16 per key, 8×15 entries (0xF0 bytes) per layer:
- layer 0 @ DLM 0x80000, layer 1 (Fn) @ DLM 0x800F0. The Fn key is code 0x5F10 at R5C10.
- Codes 0xA8–0xB5 are standard QMK media keycodes (see "Keycodes are QMK/VIA" below).
- The layers are also saved to and loaded from internal flash sectors 0x84000–0x8A000 (config code @ 0x2000FA14).
  The table @ 0x20020510 holds (index, code) override pairs (probably the Win/Mac swap).
- A full grid with pin labels is in `re/keymap.md` and `re/keymap.json`.

## Rotary encoder (confirmed)
| signal | pin |
|---|---|
| A | PD7 |
| B | PC7 |
Quadrature state = (!PD7) | (!PC7)<<1 (@ 0x20014584). Both pins are also wake sources. The encoder press is the matrix key R0C14 (code 0xA8 = mute, the same code Fn+F10 sends; confirmed with our
v0.3 firmware). **One click = one full quadrature cycle** (4 transitions, e.g. 0→1→3→2→0), measured 2026-11-26 by logging the
keyboard's consumer reports: counting a step at both state 0 and state 3 (what stock does, and our v0.3/v0.4 did)
sends **two** presses per click, 30–80 ms apart. That's why stock moves the Windows volume by 4 per click in two
visible jumps (Windows moves 2 per Vol+/Vol- press). From v0.4.1 our firmware counts one step per cycle, when the
knob returns to the detent state it rested in at boot, and the settings page sets how many presses a click sends.
R7C1 = Vol+ for 0→1→3→2→0, R7C0 = Vol- for the reverse.

## Display — ST7789, 240×135 RGB565 (1.14" IPS) (confirmed)
| function | pin / setting | evidence |
|---|---|---|
| bus | hardware **GSPI** (regs 0x81FFFFC0–CF) | byte write @ 0x20016DC8 |
| SCLK | PA2 | gspi_pin_config @ DLM 0x80B2C (SDK order clk, csn, mosi, miso) |
| CS (LCD) | **PA1** | `gspi_change_csn_pin(PB6→PA1)` before LCD traffic |
| MOSI | PA4 | pin config |
| MISO | PA3 | pin config (used by the SPI flash) |
| D/C | **PE2** | low for command (@ 0x2001D00C), high for data |
| RESET | **PC3** (inferred: probably through an inverter) | sequence 0 / 20 ms / 1 / 20 ms / 0 / 120 ms before sleep-out |
| backlight enable | **PE1**, high = on (inferred) | set 100 ms after the first frame DMA completes (@ 0xA7B4). PE1 is also PWM1 (pad function 2). Measured 2026-12-06 by eye: the backlight driver reacts slowly: PWM at 10 kHz barely dims and pulses of 8-10 us leave it dark; at 500 Hz it dims smoothly, lights from 20 us pulses, no flicker or whine (our firmware: 500 Hz, steps down to 30 us) |
| init | 11 (wait 120 ms), 36=70, 3A=05, B2=05 05 00 33 33, 21 (inversion on), … 29 | ILM 0x9FD0–0xA668 |
| window offsets | x+40, y+53 (landscape), CASET/RASET @ 0x2001D040 | |
| framebuffer | 240×135×2 = 0xFD20 bytes @ DLM 0x826FC, sent by DMA | |

## External SPI NOR flash (confirmed)
Shares GSPI with the LCD, with its own **CS = PB6**. The code sends 0x06 WREN, 0x05 RDSR (polls WIP), 0xD8 64 KB block erase (@ 0x20015C9C) and 0x90 read-ID.
**8 MB Zbit chip (ID 5E/16).** It stores the LCD sprites (below 0x90000) and up to 69 animation frames (0x3B0000+).
Uploads go over a separate vendor HID interface (usage page 0xFF1C, report ID 4). Full details in [SCREEN_FORMAT.md](SCREEN_FORMAT.md).

## RGB lighting — 104 × WS2812-style LEDs (confirmed)
| function | pin / detail | evidence |
|---|---|---|
| data out | **PB7** = PSPI MOSI (mux function 1, GPIO disabled) | LED DMA init @ 0x20012A34 |
| LED power switch | **PC2**, high = on | set before each frame, cleared with the buffer when lighting turns off (@ 0x2000F544 / 0x2000F5D4) |
| encoding | each colour bit → one SPI byte, `0xC0` = 0, `0xF0` = 1, MSB first (encoder @ 0x200170F8) | |
| frame | colour buffer 104 × 3 bytes @ DLM 0x81C04 → encoded 104 × 24 = 0x9C0 bytes @ 0x81D3C → `spi_master_write_dma(PSPI, …)` @ 0x2000F3FC | |
| DMA done | PLIC IRQ 23 (PSPI) handler @ 0x287C clears busy flag 0x80C74 | |
| layout | key index → LED index table @ 0x200208DC: 84 per-key LEDs (0–83); **LEDs 84–103 are the non-key LEDs**: side-emitting LEDs on the left/right edges plus a row of 5 inside the board (see "Board photo cross-check") | |
| edge ring order | side-light effects (@ 0x2000E6BC, count 19) walk the u16 list @ 0x200209E4: **89, 90 … 102, 88, 87 … 84**, then back to 89. So 84 is physically next to 89 and 88 next to 102: the data chain runs 84→88 one way, then restarts beside 84 and runs 89→102 the other way | order confirmed; which side is which isn't visible in firmware |
| LED 103 | not in the ring sequence and never addressed on its own; only lit by whole-strip loops (bounds check `≤ 103`). Most likely the 20th edge LED (inferred) | |
| per-key effect orders | serpentine @ 0x20021608, radial @ 0x20021578, random permutation @ 0x20021424, neighbour grid @ 0x2002094C | |

The key→LED table shows the populated layout is **75 % ANSI, 84 keys + knob**: the ISO-only slots (NUBS, ISO#, Ro), PrtSc and the knob have no LED.

## Keycodes are QMK/VIA, and the firmware is VIA-compatible (confirmed)
Every keycode the firmware uses is a standard QMK/VIA code:
- 0x00xx: HID usages, including QMK media codes: 0xA8 `KC_MUTE`, 0xA9 `KC_VOLU`, 0xAA `KC_VOLD`, 0xAB–0xB5 next/prev/stop/play/media-select/mail/calc/my-computer/web.
- 0x5F10: VIA `FN_MO13` (the Fn key).
- 0x51xx / 0x52xx: `MO(n)`.
- 0x5Cxx / 0x78xx: `RGB_*`.
- 0x5C00 / 0x7C00: `RESET` / `QK_BOOT`.
- 0x5F80+ / 0x7F00+: vendor custom keycodes (`USER00`+).

The USB descriptors include a **VIA raw-HID interface** (usage page 0xFF60, usage 0x61, 32-byte reports; descriptor @ 0x2002057C) next to the 0xFFEF OTA interface. So the stock firmware can already be remapped with the VIA app.

So the knob is Vol− / Vol+ (R7C0 / R7C1) with press = Mute, and Fn+F1…F12 = My Computer, Web Home, Mail, Calc, Media Select, Stop, Prev, Play, Next, Mute, Vol−, Vol+.

## Fn combos (confirmed unless noted)
They're hard-coded as (key index, keycode) pairs and patched into the Fn layer at config time (@ 0x2000FA44). There are two copies of the same bindings: **legacy VIA** codes @ 0x200204A4 and **current QMK** codes @ 0x20020510. The handler converts the current codes back (`−0x2080`, `−0x1B5E`), so both run the same functions.

- Lighting codes go to the dispatcher @ 0x2001EE64 and act on the lighting struct **@ DLM 0x80520**: `+1` effect (0–18), `+2` brightness (0–4), `+3` speed as a delay (0–4, lower = faster), `+0x2F` saturation, `+0x2D` LEDs off, `+0x1C`/`+0x20`/`+0x21` side-LED mode/colour/level, `+0x15` Win lock, `+0x1B` OS mode, `+0x23…+0x29` RTC time.
- Custom codes go to the dispatcher @ 0x200101B4 (table @ 0x2001FFA8).
- Long-presses are timed in the event loop @ 0x2001C1B0 from hold bits in 0x80D73.

| Fn + | keycode | action |
|---|---|---|
| Bksp | RGB_TOG | RGB on/off |
| Ins | RGB_MOD | next effect (RGB_RMOD = previous, not bound) |
| Up / Down | RGB_VAI / RGB_VAD | brightness ± |
| Right / Left | RGB_SPI / RGB_SPD | faster / slower |
| Del | RGB_HUI | hue up |
| [ / ] | RGB_SAI / RGB_SAD | saturation (the firmware moves cfg+0x2F by ∓15) |
| Q / W / E | USER01–03 | Bluetooth host 1/2/3 (BT mode). **Hold** on the current host for 60 ticks → re-pair (saves to flash 0x8B000) |
| R | USER00 | **hold** 60 ticks in 2.4 GHz mode → pair the dongle |
| Esc | RESET / QK_BOOT | **hold** 100 ticks → factory reset: clears runtime state, flags every config block to be rewritten, 3-step indicator (@ 0x2001ED18; inferred from what it clears) |
| Space | USER10 | show battery level while held (battery % / 10) |
| LGui | USER04 | Win-key lock toggle |
| Tab | USER09 | Win/Mac mode toggle (confirmed: the status screen shows a Windows / Mac Finder icon for cfg+0x1B) |
| PgUp | USER05 | side-LED mode cycle (0→2→1→3→6→0) |
| PgDn | USER06 | side-LED colour cycle (0–7) |
| Home / End | USER08 / USER07 | step the **LCD screen page** (cfg+0x21: status / animation 1 / animation 2), skipping empty animations (see SCREEN_FORMAT.md) |
| C | USER11 | LCD: switch between one static full-frame image (from 0x82704) and the normal animated, row-banded view (inferred: pause animation / static picture) |

The unbound RGB_M_* codes map to effect numbers, which names 8 of the 19 effects: plain = 6, breathe = 5, rainbow = 1, swirl = 4, snake = 11, knight = 10, xmas = 12, gradient = 15.

Full table: `re/fn_combos.md` (`re/fn_combos.py` regenerates it).

## Connection mode (confirmed)
Read once at boot from the slide switch (@ ILM 0x8918) into **0x80C0F**:

| PA7 | PC1 | 0x80C0F | mode | evidence |
|---|---|---|---|---|
| low | high | 0 | Bluetooth | BT host-select code only runs when mode == 0 |
| high | low | 1 | 2.4 GHz | the remaining wireless mode |
| high | high | 2 | USB wired | mode 2 configures the USB endpoints (0x80100828…) @ 0x8D2E |

## Battery and charging (confirmed unless noted)
| item | detail |
|---|---|
| battery voltage | ADC on GPIO **PD1** vs GND (analog 0xEB = 0xAF @ 0x8C44; PD1 set up as an ADC pin @ 0x8BF4), Vref 1.2 V, prescale 1/4, VBAT divider off, flash / efuse calibration. Corrected 2026-11-28: earlier read as the internal VBAT channel. Stock's range at the pin is 1510 mV = 0 % to 2035 mV = 100 % (0x113A / 0x1138, set @ 0x8C64), so the cell most likely reaches PD1 through a 1:2 divider (inferred) |
| sampling | 8 samples, sorted, middle 4 averaged (@ 0x20012500), scaled with the calibration at 0x1134 / 0x1136 (Vref, offset); % linear between the thresholds, readings ≤ 1200 mV ignored |
| battery % | DLM **0x80C30**, with hysteresis: may only rise while external power is present and only fall without it |
| **PE3** | external USB power present (high = plugged in) |
| **PC0** | charger "charge complete / standby" output, active-low: PE3 high + PC0 low for 3 samples → 100 % (@ 0x200126E0) |

## Real-time clock — PCF8563/BM8563-compatible on I²C (confirmed)
| function | pin |
|---|---|
| SCL | **PC5** |
| SDA | **PC6** |
The I²C is bit-banged (byte write @ 0x20010C84, start/stop @ 0x20010D28, ACK wait @ 0x20011B50); stock drives
both lines push-pull (port C registers 0x140312 / 0x140313) with ~1 us delays. Our driver (v0.7, `firmware/src/rtc.c`)
drives SCL the same way and SDA open-drain at ~100 kHz. Address 0xA2/0xA3 (7-bit 0x51). The time-set routine @ 0x20011C40 writes registers 2–8 (sec, min, hour, day, weekday, month, year) from cfg+0x23…+0x29, then control register 0 = 0 to start the clock. Most likely it drives a clock shown on the LCD.

## 32 kHz crystal (inferred)
**PD0** gets a short 50 % PWM burst inside a routine (@ 0x200165A4) that writes the 32 kHz-oscillator analog registers and retries up to 10 times until the slow-clock timer ticks. That's the SDK's 32.768 kHz crystal kick-start, so PD0 is on the 32 kHz crystal circuit.
**Doubt (board photo):** only one crystal (Y1) sits at the MCU; the visible 32 kHz-style crystal (Y2) belongs to the RTC chip U9. The kick-start code may run whether or not a crystal is fitted, so PD0's role is **unconfirmed**.

## Other pins
| pin | use | confidence |
|---|---|---|
| PA5, PA6 | USB D− / D+ (GPIO disabled, mux to USB @ 0x8DF4) | confirmed |
| PA7, PC1 | 3-position connection switch (see Connection mode) | confirmed |
| PE3, PC0 | USB power present / charge complete (see Battery) | confirmed |
| PD0 | 32 kHz crystal kick-start (see above) | unconfirmed (photo shows no 32 kHz crystal at the MCU) |
| PC5, PC6 | RTC I²C SCL / SDA | confirmed |
| USB | VID 0x320F, PID 0x5055, strings "M87", "TLSR9511"; OTA HID interface on usage page 0xFFEF | confirmed |

## Wake-up sources (pre-sleep @ 0x2001228C)
PE0, PD2–PD6 (all rows), PC4, PC1, PA7, PE3, PD7, PC7. Before sleep, every column is driven low so any key press wakes the board.

## Board photo cross-check (underside photo from the user; the view is mirrored left↔right)
| photo shows | matches firmware finding |
|---|---|
| U6: QFN MCU with crystal Y1, inductor L2 and an **RF1** antenna area | TLSR9511 with radio (BT / 2.4 GHz modes) |
| U10: SOIC-8 next to the MCU | external SPI NOR flash (8 MB, LCD images) |
| U9: SOIC-8 with its own crystal **Y2** | PCF8563/BM8563-type RTC on PC5/PC6 |
| U1: SOIC-16 beside a row of transistors Q1–Q6, QL4, QA6 (7 drivers) | 3-to-8 decoder (74HC138-class) for columns 8–14 (7 decoded columns) |
| **ENC1** at the top corner (EC11-style, switch pins) | rotary encoder (PD7/PC7); the press is matrix key R0C14 |
| **TFT1**: 8-pin FPC, test points TP1–TP8 beside it | ST7789 LCD (SCK, MOSI, CS, D/C, RST, backlight + power) |
| 84 switch sockets, ANSI; the screen and knob replace PrtSc/ScrLk/Pause | key→LED table: 84 lit keys, PrtSc slot empty |
| per-key 4-pin RGB LEDs (DI/DO/V/G) | WS2812-class chain on PB7 |
| **LED87–91**: 5 RGB LEDs in a row inside the board (screen/knob area) | part of the 20 non-key LEDs |
| side-emitting LEDs only on the **left and right edges** (LED92…LED105 labels) | the other non-key LEDs |
| white 6-pin connector at the top (pads incl. D+, D−, GND) | USB arrives from a separate small board; PA5/PA6 = USB D−/D+ |

The silkscreen LED numbers don't have to match the data-chain order. The firmware's 20 non-key LEDs are therefore probably **5 in the internal bar + ~15 on the side edges**, not all on the edge. Which chain index is which physical LED isn't settled. The firmware's 19-step ring sequence (89→102, 88→84) plus LED 103 fits this count but can't be placed from the photo.

No obvious labelled SWire (SWS) programming pad is readable in this photo. That only matters for the last-resort recovery in RECOVERY.md.

## Not recovered yet
- Exact wiring of the decoder's A/B/C inputs (doesn't matter for firmware: just reuse the codes above).
- The remaining 11 RGB effect names (indices 0, 2, 3, 7–9, 13, 14, 16–18).
- ~~Which edge of the case the ring starts on~~ **Settled on the keyboard (2026-11-27, LED finder):** 84-88 = the middle strip (between the Ins/Del block and the arrows) left to right, 89-95 = the right edge bottom to top, 96-102 = the left edge top to bottom, 103 not visible. So the silkscreen LED87-91 strip is chain 84-88, and stock's 19-step ring (89 -> 102, 88 -> 84) runs up the right edge, down the left edge, then along the strip right to left.
- The 2.4 GHz / BLE stack layout (only relevant if you keep wireless).
