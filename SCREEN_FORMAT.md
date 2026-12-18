# M87 LCD image format (recovered statically from the stock firmware)

Confidence: **confirmed** = read from the code path · **inferred** = strong evidence, not proven.
Nothing here has been tried on the keyboard.

## Hardware
- Panel: ST7789, 240×135 landscape, RGB565, offsets x+40 / y+53 (see HARDWARE_MAP.md).
- Pictures live in an **external SPI NOR flash** on the LCD's SPI bus, with its own CS on **PB6**.
  - At boot the firmware sends 0x90 (Read Manufacturer/Device ID) and only enables the image features if the result
    is **0x5E / 0x16**: Zbit Semiconductor, 64 Mbit = **8 MB** (@ ILM 0x8A8C, flag 0x80D5A = 0x165E). (confirmed)
- Reading: `flash_read_into_framebuffer(addr, len)` @ 0x20017294 sends a 24-bit address and DMAs `len` bytes
  **straight into the framebuffer** at DLM 0x826FC (0xFD28 bytes long). There's no decoding step. (confirmed)

## Pixel format (confirmed)
**RGB565, big-endian (high byte first), row-major, no padding.** The framebuffer bytes go to the ST7789 unchanged.
Red = `F8 00`, green = `07 E0`, blue = `00 1F`.

## Two containers
### 1. Sprite / static image: 8-byte header + pixels
| offset | size | field |
|---|---|---|
| 0 | u16 BE | x0 |
| 2 | u16 BE | y0 |
| 4 | u16 BE | x1 (exclusive) |
| 6 | u16 BE | y1 (exclusive) |
| 8 | (x1−x0)·(y1−y0)·2 | RGB565 BE pixels |

- The flush routine (@ ILM 0x7554) uses the header directly as the LCD window and draws the pixels from offset 8.
- A per-sprite type byte (0x80E13) can shift x by fixed amounts (+7, +0x14, +0x15, +0x1C, +0x2A, +0x31, +0x38, +0x3F)
  and/or y by +0x18, so one digit glyph can be drawn in several clock positions.
- A full-screen static picture is the same format at 0xFD28 bytes.

Status-screen sprites seen in the stock code (all in the **asset region below 0x90000**):

| size read | geometry | flash addresses | selected by |
|---|---|---|---|
| 0x550 | 26×26 at (10,51) | 0x13CE8 / 0x14238 | **Caps Lock** on/off (filled / outline up-arrow), state bit 0x80E2A.1 |
| 0x550 | 26×26 at (48,93) | 0x127A8 / 0x12CF8 | **Win-key lock** (padlock), cfg+0x15 |
| 0x550 | 26×26 at (48,51) | 0x13248 / 0x13798 | **OS mode**: Windows logo / Mac Finder face, cfg+0x1B |
| 0x388 | 32×14 at (198,9) | 0x14788 (charging bolt), 0x14B10, 0x14E98, …, 0x16AD8 (full) | **battery** icons by battery-% |
| 0xF6 | 7×17 at (24,8) | 0x449F0 | a digit glyph (dash) for the clock |

**Confirmed from the flash dump (2026-11-26):** every header above decodes to a valid on-screen window, and the
pictures match their roles. Decoded copies are in `backups/decoded/` (not in git).

(The exact width/height of the 0x388 and 0xF6 sprites is set by their headers in flash. Only the pixel count is known.)

### 2. Animation frame: raw, no header
- **Exactly 0xFD20 bytes** (240×135×2), one per 64 KB flash block.
- Frame *n* of animation 1 is at **(0x3B + n) × 0x10000**. Animation 2 follows immediately after animation 1:
  **(0x3B + n₁ + n) × 0x10000**.
- Both animations share blocks 0x3B–0x7F, so **69 frames in total** (the firmware clamps counts to 0x45 = 69).

## Flash map (8 MB)
| range | contents |
|---|---|
| 0x000000–0x08FFFF | assets: sprites, glyphs, icons (upload cmd 0x24 refuses addresses ≥ 0x90000) |
| 0x000000 | full-screen picture with header (240×135): the status-screen background (black, thin divider line) |
| 0x090000–0x3AFFFF | **boot animation**: 50 raw frames, one per 64 KB block (0x09–0x3A); the "MASH" logo assembles, glows as an outline, then turns solid. Played by the frame-counting-down loop @ ILM 0x77E8 (block 0x3B − n) |
| 0x3B0000–0x7FFFFF | user animations, one frame per 64 KB block. Factory: animation 1 = 45 frames of the solid "MASH" logo, animation 2 = 24 frames of a spinning clover/cross logo. Together they fill the chip exactly |

## Screen modes (lighting/UI config struct at DLM 0x80520)
| byte | meaning |
|---|---|
| +0x21 | screen page: 0 = status screen, 1 = animation 1, 2 = animation 2, 3 = status variant (confirmed from the dispatcher @ ILM 0x7844) |
| +0x22 | animation 1 frame count (≤ 69) |
| +0x2E | animation 2 frame count |
| +0x2B/+0x2C | frame delay, u16 LE, in **ms** (counter 0x80C2C is bumped by the TIMER1 IRQ, period 24 000 clocks = 1 ms at the standard 24 MHz pclk). Stock default 100 = 10 fps |
| +0x23…+0x29 | RTC time (sec, min, hour, day, weekday, month, year) |

- **Fn+Home / Fn+End** step +0x21 through the pages, skipping an animation with 0 frames. (Earlier I wrongly labelled
  these "side-LED level".)
- **Fn+C** switches between the normal view and one full-frame static image.

## Upload protocol (decoded statically, not verified on hardware)
A separate **vendor HID interface: usage page 0xFF1C, usage 0x92, report ID 4**, with 63-byte OUT and 7-byte IN reports.
It's distinct from the OTA interface (0xFFEF) and the VIA interface (0xFF60). Handler: switch @ ILM 0x90FC, table @ 0x2002202C.

### Request (one 64-byte OUT report)
| byte | meaning |
|---|---|
| 0 | 0x04 (report ID) |
| 1–2 | ignored (only copied out of the USB FIFO) |
| 3 | command |
| 4 | payload length (≤ 56 in one report; config commands accept ≤ 63) |
| 5–7 | 24-bit little-endian address / offset |
| 8… | payload |

### Reply (8 bytes: report ID 4 + 7 bytes)
The keyboard echoes the 8-byte header (@ ILM 0x9550). For 0x03/0x05 it puts the first 4 payload bytes into bytes 4–7.
For an **unknown command, byte 7 = 0xFF** (NAK, @ 0x93E0). Like OTA, the host should wait for each echo before sending
the next report. **Erases run before the echo**, so allow a long timeout (up to about 64 blocks × the chip's 64 KB erase time).

### Commands
External flash page-programs go through 0x2001739C, which splits at 256-byte page boundaries itself. NOR flash can only
be programmed after an erase, so a target block must have been erased first.

| cmd | effect | auto-erase when the address/offset is 0 | confidence |
|---|---|---|---|
| **0x21** | program at **0x3B0000 + offset** (< 0x800000): animation frames | none | confirmed |
| **0x22** | program at **0x90000 + offset**, bounded by the end of the animations (0x3B + n₁ + n₂ blocks, from the counts **in RAM**) | **blocks 9 … 0x3B+n₁+n₂−1** (0x090000 up to the end of the animations) | confirmed |
| **0x24** | program at absolute **addr < 0x90000**: assets | **blocks 0–8** (the whole asset region: sprites, and probably the full-screen picture at 0x000000) | confirmed |
| **0x34** | program at absolute **addr < 0x800000** | **whole chip, blocks 0–0x7F** | confirmed |
| 0x23 | open flash session: if bits 0–1 of 0x80D73 are clear, set both and reset a counter | – | confirmed (role inferred) |
| 0x02 | clear "host active" (0x80D71.4); if a session is open, close it | – | confirmed (role inferred) |
| 0x01 | set "host active" (0x80D71.4) | – | confirmed (role inferred) |
| **0x06** | write ≤ 64 bytes into the **lighting/screen config record** at byte `offset` (0–0x3F). **Offset 0 starts a new 64-byte record** (wear-levelled in internal flash at 0x83000; the sector is erased when full) and flags "config changed" | – | confirmed |
| 0x05 | same as 0x06 but into the current record (no new record) | – | confirmed |
| 0x03 | same, for the second settings record (struct 0x80560 ↔ internal flash 0x82000) | – | confirmed |

The config writes go to flash only. The RAM copy at 0x80520 isn't reloaded by them: the "config changed" step only
re-validates the RAM frame counts (n₁ + n₂ ≤ 69). **New counts and delay probably take effect after a re-plug/reboot**,
when the newest record is loaded (inferred).

### Config record (64 bytes = struct at DLM 0x80520; stock defaults)
| byte | field | stock |
|---|---|---|
| +0x01 | RGB effect | 1 |
| +0x02 | brightness (0–4) | 4 |
| +0x03 | speed delay (0–4) | 2 |
| +0x15 | Win lock | 0 |
| +0x1B | OS mode | 0 |
| +0x1C / +0x20 | side-LED mode / colour | 0 / 0 |
| +0x21 | screen page | 0 |
| +0x22 | **animation 1 frame count** | **45** |
| +0x23…+0x29 | RTC time | 00 00 0C 00 04 12 23 |
| +0x2B/+0x2C | **frame delay, ms (u16 LE)** | **100** |
| +0x2D | RGB off | 0 |
| +0x2E | **animation 2 frame count** | **24** |
| +0x2F | saturation | 0 |
| others | 0x05–0x08, 0x14 = 0xFF; 0x19 = 0x0B; 0x1D = 0x04; 0x1E = 0x02; 0x1F = 0xFF; 0x2A = 0x01; rest 0 | |

The stock content fills the animation area exactly: 45 + 24 = 69 frames = blocks 0x3B–0x7F.

### Safety rules (no read-back exists)
**There's no read command**, so nothing on the external chip can be backed up over USB.
- **Never send 0x24 or 0x34 with address 0, or 0x22 with offset 0.** They erase the factory icons, picture(s) and the
  0x090000–0x3AFFFF boot animation. We now have a full backup (`backups/external_*.bin`), but restoring it would
  need our own firmware to write the external flash, which doesn't exist yet.
- Animation frames (0x3B0000+) are the only area we can rewrite safely, and only once those blocks are erased. The one
  erase that covers them (0x22@0) also wipes the boot animation at 0x090000–0x3AFFFF. **There's no frames-only erase**, so a safe animation
  upload needs a decision here (see `tools/m87img.py upload-plan`).
- Config records are safe: the stock Fn+Esc hold does a factory reset of them.
- None of this touches the internal firmware, so RECOVERY.md isn't affected.

## Tools
`tools/m87img.py` (offline, tested in `tools/test_m87img.py`):
- `sprite` / `frame` / `anim`: PNG or GIF → the formats above, with flash addresses.
- `decode`: .bin → PNG, to check the result.
- `packets`: dry-run listing of the upload reports. It doesn't send anything, and refuses the three erasing variants
  unless explicitly allowed.
- `upload-plan gif1 [gif2]`: dry-run of a full animation replacement (host-active, session, the single 0x22@0 erase,
  all frames via 0x21, a new config record via 0x06, host-done). It refuses to run unless you pass
  `--i-accept-wiping-0x90000-0x3AFFFF`, because there's no frames-only erase.
- 15 offline tests, including that the built-in stock config record is byte-identical to the firmware image.

## Not decoded yet
- The RTC fields' encoding (binary vs BCD; the stock default mixes 0x0C and 0x12/0x23).
- Whether the host must also send 0x01 / 0x23 / 0x02 for the firmware to accept writes. The write handlers don't check
  those bits, so they look optional.
- Whether the vendor PC app uploads exactly this way (we don't have it).
- Nothing in this document has been tried on a keyboard.
