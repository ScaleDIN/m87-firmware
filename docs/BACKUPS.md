# Flash backups

Taken 2026-11-26 with safe shell v0.2 (`python flasher/m87flash.py dump internal|external …`), read twice
each, byte-identical both times. The files live in `backups/`, which is **git-ignored on purpose**: they hold
data unique to this keyboard (see below). Keep a copy somewhere safe outside this folder too.

| file | chip | size | SHA-256 |
|---|---|---|---|
| `backups/internal_1.bin` (= `_2`) | internal, Puya MID 0x146085 | 1 MB | `98af935638bf114d5b5519f6b2bfef1d0d102e08ca986dbb7e5974ebb18b53d8` |
| `backups/external_1.bin` (= `_2`) | external, Zbit JEDEC 5E 40 17 (REMS 5E 16) | 8 MB | `5abfed050604d38e541969a6b35903a7f63bb3755e49beeffae31258a9b93be7` |

Speed: internal 1 MB in 19 s, external 8 MB in 150 s (about 55 KB/s, limited by the 64-byte HID reports).

The settings page makes the same two files (Backup card: **Back up keyboard memory…** / **Back up screen memory…**,
named `m87-keyboard-memory-<date>.bin` / `m87-screen-memory-<date>.bin`), with the same read-only commands, so
nobody needs Python for them; it offers both right after a firmware install, and a screen backup before the first
animation install.

## Internal flash at the time of the dump
| range | contents |
|---|---|
| 0x00000 | stock firmware, boot flag cleared (0x00) by our updater: the inactive bank |
| 0x40000 | safe shell v0.2, flagged `K`: running (later replaced by stock via `restore`) |
| 0x3F000 / 0x7F000 | self-test sectors: blank |
| 0x82000 | settings record (`AA 55 …`, contains 0x320F/0x5055) |
| 0x83000 | lighting/screen config, 2 records (wear-levelled); record 1 differs from default only at +0x2A |
| 0x84000–0x87000 | keymap layers 0–3; Fn layer holds the current-QMK codes (7C00, 7820, 7F0x…); otherwise factory defaults |
| 0x89000 | 384 bytes (side-LED or macro data, not decoded) |
| 0x8B000 | 16 bytes of connection state (probably BT channel/pairing) |
| 0xFB000, 0xFE000, 0xFF000 | Telink system areas: calibration and what looks like the **Bluetooth MAC address** (0xFF000). **Unique to this keyboard, can't be recreated: the main reason to keep this backup** |

## External flash
Every 64 KB block is in use; see SCREEN_FORMAT.md ("Flash map") for the layout. Decoded pictures
(status icons, boot animation, both user animations) are in `backups/decoded/`, produced with `tools/m87img.py`.

## Restoring
Nothing can write these back yet. The stock firmware offers no read-back and only partial writes (SCREEN_FORMAT.md);
a future firmware of ours could restore either chip from these files.
