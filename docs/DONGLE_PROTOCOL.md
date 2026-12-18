# M87 2.4 GHz dongle link: reverse-engineering notes

**Works on the keyboard (2026-12-06, build 0xFFA97F90):** typing, modifiers, media keys and autorepeat through the
stock dongle, using the pairing stock left at 0xFB000. Implementation: `firmware/src/ble/rf24.c`.

**Correction found on hardware:** the dongle's ack block starts with **0x57**, not 0x37. `re/andes.py` swapped
bits 5 and 6 of the `beqc` / `bnec` constant (fixed; `re/fw_ann.lst` still shows the old values for constants of 32
or more, so treat those with care). Also learned on hardware: **the dongle releases keys it stops hearing about**, so
held keys must be reported again (we do it every 10 ms); stock's link task looked silent when idle in the emulator
because no key was held.

Static analysis of the stock image (`flasher/stock/m87_stock_fw.bin`, listing `re/fw_ann.lst`) plus running stock code
in an emulator (`re/emu24.py`: Unicorn + the Andes custom instructions). Nothing here has been tried on the keyboard
or the dongle yet. Addresses: `0x2000xxxx` = flash; low addresses = the RAM copy of hot code, which sits at flash
address + 0x200000B0 (RAM 0x1B78 = flash 0x20001C28). **Code in that RAM range runs from RAM: compute its PC-relative
call targets from the RAM address.** Started 2026-12-06.

## Summary: what our firmware would have to do
1. Radio: Telink **private 2M, TPLL format** (`rf_set_pri_2M_mode`), **5-byte access code**, sync threshold 0x26
   (0x80140C4E) and the two single-bit differences below; RX pipe 0 only.
2. Access code from the stored link ID: link ID 0x11223344 gives `77 33 22 11` + `44` (pairing record at 0xFB000, read only).
   Start in link state 2 (as stock does with a stored pairing): no handshake, just send; acks make it state 3.
3. 16 channels 2405-2476 MHz; after 3 missed acks in a row move 4 channels on (mod 16).
4. Each report: one packet `rf_start_stx2rx` (TX, then RX for ~400 us: RX timeout 0x190), TPLL payload of 49 bytes:
   `06` + 3 copies of the 16-byte short block (6-key, media) or 2 copies of the 24-byte long block (NKRO).
   Block: `[01|0D][seq][MAC0][MAC1][type][len][data padded][CRC-16/MODBUS LE]`. MAC0/1 = flash 0xFF000 bytes 0, 1.
5. Dongle's ack: TPLL payload `07` + 3 copies of `57 82 xx crc16`; on ack: seq + 1, next report; `xx` -> host lock
   lights (most likely). Reports are resent until acked. **Keep-alive every 10 ms** with nothing to send (corrected
   2026-12-18, see "Idle keep-alive").

## Radio set-up (2.4 GHz mode)
Mode 1 (switch on 2.4G) runs RAM 0x14B4 (flash 0x20001564) from the main init (0x20009C54); Bluetooth (mode 0) runs
the BLE-1M set-up 0x20006D2C instead. Captured in the emulator and compared with the current SDK's driver library:
**`rf_set_pri_2M_mode`, 44 of 48 registers the same**. Stock's differences:

| register | stock | SDK pri 2M | meaning |
|---|---|---|---|
| 0x80140805 | 5 | 4 | access code length 5 bytes |
| 0x80140C4E | 0x26 | 0x1E | sync threshold (for the longer access code) |
| 0x80140C20 | 0x84 | 0x8C | one bit (SDK version or tuning) |
| 0x80140C4C | 0x4D | 0x4C | one bit |

Other values it sets: 0x80140800 = 0x1F, 0x80140802 = 0x43, 0x80140803 = 0x44, 0x80140804 = 0xEA, 0x80140A04 = 0x70
(TX settle), 0x80140A0C = 0x54, RX pipe 0 only (0x80140C4D = 1). The emulated set-up stopped at RAM 0x16EC (an
unmapped read): anything after that point is not captured yet.

After the emulation stopped (read by hand): RX DMA into DLM 0x814E8, TX/RX DMA FIFO settings (0x801004F2/F3/F6 =
8 / 2 / 8), radio IRQ enabled in the PLIC (0xE4002000 bit 15) and the IRQ mask 0x80140A1C |= 7. Nothing else.

TX (RAM routine 0x52EC): channel from the table, frequency registers 0x80140E44/45, DMA source 0x80100448, start
tick 0x80140A18, **RX timeout 0x80140A0A = 0x190 (400 us)**, command 0x80140A00 = **0x87 = STX2RX** (what the SDK's
`rf_start_stx2rx` does): TX, then listen for the ack in one operation. Link control 0x80140A02 = 0x45,
0x80140A16 = 0x29 (| 4 before the start), 0x80140828 = 0x80.

Idle: **wrong until 2026-12-18**: stock sends a keep-alive every 10 ms (see "Idle keep-alive" below); the emulator
showed nothing because it never advanced the 1 ms counter that triggers it.

## Access code (the link address)
- **Paired link:** 0x2000F1A4(id): `(id & 0xFFFFFF00) | 0x77` -> 0x80140808, `id & 0xFF` -> 0x8014080C. `id` = DLM
  **0x819D0**, loaded at boot from the pairing record.
- **Before pairing:** fixed `0x4A5B6C71` + `0x55` (0x20013140).
- The factory RF test (EMI, a USB command) uses Telink's test code 0x29417671 and the 250K / BLE-2M set-ups
  (0x20019FB4, 0x2001A0E0): test only.

## Channels and hopping
- 16 channels, index DLM **0x80D6C**, table at flash **0x20021AA0** (+2400 MHz):
  **2405, 2409, 2413, 2417, 2422, 2426, 2430, 2435, 2440, 2445, 2450, 2455, 2460, 2465, 2470, 2476 MHz**.
- Missed ack (0x2000C4A8): miss counter 0x80C64 + 1; **after 3 misses: index = (index + 4) & 15**. While linked a
  second counter 0x80CF2 runs: **350 misses -> link lost** (state 0x80DFD 3 -> 2, reconnecting).
- Ack (0x2000C530): sequence 0x80E5C + 1, miss counters cleared.
- TX power (2026-12-17): 0x20019E98 = the SDK's `rf_set_power_level` (level bit 7 -> 0x80140E3C bit 6, low 6 bits
  split over 0x80140E26 bit 7 / 0x80140E27 bits 0-4). Its argument is a byte of the MAC sector 0xFF000 read at boot
  (0x20009F58): **byte 9 = link power** (0x9289D, set before each report, 0x2001311C, and after pairing, 0x200134E0),
  **byte 10 = search power** (0x9289E, 0x20013290), byte 11 (0x9289F) unknown. Blank (0xFF) -> defaults **0x12 =
  +5.7 dBm** (link, VANT mode), **0x86 = -8.8 dBm** (search: pairing works at close range only), 0x96 (byte 11). This
  keyboard's bytes 9-11 are blank (backups/internal_1.bin). Our firmware did `rf_set_power_level(RF_POWER_P0dBm)`, but
  in this SDK that macro is an *index* (13), read as level 13 = VANT mode, roughly +4 dBm; fixed: same bytes and
  defaults as stock (`rf24_tx_level`).

## Key reports (keyboard -> dongle), captured in the emulator
Reports go into a 16-entry queue at DLM **0x81724** (entries of 18 bytes: `[type][len][data]`, write index 0x81844,
read index 0x81845) through 0x2000C144(data, type, len). Types:

| type | len | content |
|---|---|---|
| 0x24 | 8 | keyboard report (modifiers, 0, 6 keys) from 0x80E30 |
| 0x27 | 15 | NKRO bitmap from 0x92735 |
| 0x25 | 2 | consumer (media) usage from 0x80DED |
| 0x26 | 2 | system control (likely) from 0x80E7D |
| 0x23 | 7 | **mouse** (mouse keys) from 0x80D9D: buttons (keycodes 0xF4-0xF8 -> bits 0-4), 4 movement bytes (0x2001F5D0, keycodes 0xF0-0xF3), wheel (0xF9 +1 / 0xFA -1), horizontal wheel (0xFB -1 / 0xFC +1); 0x2000BFE4 |

The link task (0x20012A74) sends the head entry; entries of len <= 8 go as a short packet. Emulated, link state 3,
one report "A" down (`24 08 00 00 04 00 00 00 00 00`), the TX buffer handed to 0x52EC:

```
0d 00 80 00 | 31 06 | 01 00 00 00 24 08 00 00 04 00 00 00 00 00 8d 3b | 01 00 00 00 24 08 00 00 04 00 00 00 00 00 8d 3b
```
- TPLL TX buffer as in the SDK demo (`app_pri_mode.c`): `[DMA word = rf_tx_packet_dma_len(len + 1)][len][payload]`:
  `0d 00 80 00` = 50 bytes, `0x31` = 49-byte payload, which starts with frame type **`06`** (report; `02` = search).
- **Short block** (16 bytes, **3 copies**): `01`, `seq` (0x80E5C), the u16 from 0x80DF8 (= flash 0xFF000 bytes 0-1,
  the MAC; 0 in the emulation), the queue entry padded to 10 bytes, **CRC-16/MODBUS** (poly 0xA001 reflected, init
  0xFFFF; RAM 0x1718) over the first 14 bytes, little-endian. Full capture (6-key "A"):
  `06 | 01 00 00 00 24 08 00 00 04 00 00 00 00 00 8d 3b | (same) | (same)`
- **Long block** (24 bytes, **2 copies**, entries of 9-16 data bytes, e.g. NKRO): `0D`, seq, u16, the entry padded to
  18 bytes, CRC over 22 bytes. Capture (NKRO, one bit set):
  `06 | 0d 00 00 00 27 0f 00 00 00 10 00 00 00 00 00 00 00 00 00 00 00 00 f6 4e | (same)`
- 0x80DF8 at start-up (0x20009C98): `(word at 0x92894 & 0xFFFFFF) | 0x02000000`; 0x92894 = 0x32 bytes read from the
  MAC sector 0xFF000 (stock writes random bytes there if it is blank).

## Dongle -> keyboard (RX handler RAM 0x1AAC / flash 0x20001B5C)
RX buffer = TPLL layout: [DMA word][len at +4][payload from +5]. While linked (0x80DFD != 1) the payload's frame
type (+5) must be **07**, then from +6:
- **Ack:** up to 3 copies of a 5-byte block `[0x57][0x82][x][crc16 of the 3 bytes]`; the first with a good CRC
  counts. If a report was in flight (0x80E5B = 2) the queue moves on; **x -> 0x80E2A** (most likely the host's lock
  lights); after 5 acks the link state becomes 3 (linked).
- **Long packet:** 41 bytes from +6 with CRC at +0x2F, `0x57 ?? 0x8C`, dispatch on byte +9 (table 0x20020098):
  the command tunnel, see below.

## Command tunnel (VIA through the dongle), emulated 2026-12-09
The dongle's raw-HID interface (320F:5088, interface 1, usage page 0xFF60) forwards each 32-byte VIA command to the
keyboard. Whole sequence run on stock's code in `re/emu_tunnel.py` (RX handler RAM 0x1AAC, VIA task 0x2001D318, link
task 0x20012A74 from its real entry); `firmware/host/test_rf24.py` replays it against our code byte for byte.

Dongle -> keyboard (TPLL payload): `07 57 80 8C [sub] [len] [data] [sum] ... [crc16 at 42]`, CRC-16/MODBUS over bytes
1..41, sum = low byte of sub + len + data (checked only for B0). Any valid one also acks a report in flight.
Sub-types (table 0x20020098, sub - 0xB0 = 0..6; others act as a plain ack):

| sub | handler | what stock does |
|---|---|---|
| B0 | 0x1D38 | only in tunnel state 0: sum OK -> copy len bytes to 0x92424, len -> 0x80C50, **state 1** |
| B2 | 0x1DA0 | only in state 2: **state 3**, 0x80CB5 = 3 |
| B3 | 0x1D10 | **the PC sleeps**: `[len][1][len + 1]` -> 0x80D36 = 1, counter 0x80E66 = 1; the link task deep-sleeps (0x20011F98) when it passes 59 (60 ticks, ~3 s) |
| B4 | 0x1CD0 | `[len][x y z][x + y + z]`: stored in stock's config record (0x8072C, flash 0x8B000) if different, 0x80C62 = 1 -> one **B5** echo |
| B6 | 0x1C5C | same format, only right after a B4 (0x80C62 = 1): stored, 0x80C62 = 2, nothing sent |
| B1, B5 | 0x1C1C | ack only |

Tunnel state 0x80DCA:
1. **state 1**: key reports still go out; the main-loop VIA task (0x2001D318, mode 1) runs the command in place in
   0x92424 and sets **state 2**.
2. **state 2**: the link task sends, on every send slot instead of reports (they wait), the reply
   `06 0C [seq] [mac0] [mac1] 30 [len] [32 bytes] [sum] 00...` (49-byte payload, no CRC; sum = 0x30 + len + data).
   The dongle's plain acks change nothing: **only B2 ends it**. Captured for VIA 0x01:
   `06 0c 00 00 00 30 20 01 00 0b 00 .. 00 5c 00 .. 00`.
3. **state 3**: the same buffer with sub-type **B7** and length 0, the old reply bytes left in place
   (`06 0c 00 00 00 b7 00 01 00 0b .. 5c ..`); 0x80CB5 counts down on each send. Once it is 0, the next frame-07
   packet from the dongle (checked before anything else, 0x1AF0) sets **state 0**. With an ack after each: 3 B7s.
- Tunnel packets carry the current report sequence number (0x80E5C) and don't advance it (in-flight marker 0x80E5B
  = 0x0C, not 2).
- **B5 (keyboard -> dongle, link task 0x20013250)**: `06 0C [seq] [mac0] [mac1] B5 04 [x y z] [x + y + z] 00...`, sent
  once in the link-task pass that saw a B4, no ack wanted (emulated: `06 0c 00 00 00 b5 04 11 22 33 66 00..`).
  x y z are opaque to stock: nothing but this echo reads them (the byte after them, 0x8072F, is the battery %), so
  most likely the dongle keeps its own settings in the keyboard. Our firmware echoes from RAM and never writes
  0x8B000; from the dongle's side that is the same (stock only ever sends them back right after a B4).
- Our firmware (2026-12-09): B3 -> deep sleep 3 s later unless a key is pressed (battery only, not during a save,
  install, host command or Fn+R search); B4 -> one B5; B6 ignored. Host tests replay the emulated bytes.
- Timeout: 0x80E62 counts stock's tick while the state isn't 0; over 200 -> state 0. ~10 s if the tick is 50 ms (inferred:
  Fn+Q/R holds are 60 ticks, ~3 s); we use 10 s.
- ~~Stock has no idle keep-alive~~ **wrong, corrected 2026-12-18: stock sends one every 10 ms** ("Idle keep-alive"). Old note:
  so the dongle can only deliver a command right after one of the keyboard's packets. Our firmware adds polls
  (the current key state again, once a second, every 20 ms for 10 s after tunnel traffic).

**The settings page through the tunnel** (2026-12-09, `firmware/src/via_frame.c`, page class `ViaDev`): VIA
id **0xF5** (usevia.app never sends it; stock's VIA task handles ids up to 0x15, so for 0xF5 its default case runs (inferred,
not seen) and the page
then times out, which is how it tells stock apart). A 64-byte settings command becomes the message
`[cmd][len][payload]`, sent in 30-byte pieces `[F5][n | 0x80 on the last][30 bytes]`; the answer to the last piece
is reply piece 0 (`[F5][n | 0x80 if last][30 bytes]`), further pieces with `[F5][0x40 | n]`; errors `[F5][FF][code]`.
The updater (0x02) and the flash readout (0x10-0x12) are refused, as over Bluetooth. A settings read (0x21, 56
bytes) is 1 piece out + 3 back = 3 tunnel exchanges.

**The 2026-12-06 incident build** (PC went to sleep) differed from this: it ended its reply on the first plain ack,
never sent B7, and then took the dongle's repeated B2 as a new command and answered it with a 0x30 reply of
`FF 00 ..`. Fixed in the build after it; not yet tried on hardware.

### Link states (0x80DFD)
0/1 = searching on the fixed address (pairing); **2 = start-up with a stored pairing** (0x20009DFE; sends reports on
the link address straight away); 3 = linked (after 5 acks); 350 misses while linked -> back to 2.

## Idle keep-alive (found 2026-12-18, after the hardware test)
Hardware first: on **stock**, VIA 0x01 sent to the dongle (0xFF60) was answered in **0.01 s** (`01 00 0b`), no stray
keys. On ours (0x49CA908A) the dongle forwarded the command (B0, later B2; ~33 tunnel packets per command) but the
host never got a reply, and stray keys (`k`/`l`) were typed.

Cause of the speed difference, from the stock image:
- Timer 1 (capture 0x80140148 = 0x5DC0 = 24000 ticks at 24 MHz = **1 ms**, set up at 0x20016F44) is polled by the tick
  routine RAM 0x7DF8 (status 0x80140143 bit 1), which counts **0x80E65** up once per ms (with other tick counters).
- Link task 0x20012C48: queue empty (0x81844 == 0x81845), nothing in flight (0x80CE8 == 0) and **0x80E65 > 9** ->
  0x80E65 = 0 and push **type 0, len 1, data [0x80CB0] = 00** (0x2000C144). Sending a report also clears 0x80E65.
- Emulated (`emu_tunnel.py` state, 0x80E65 = 10): `06 | 01 seq mac0 mac1 00 01 00 00 00 00 00 00 00 00 crc16` x 3,
  in flight = 2: it takes a sequence number and is acked like any report.
So stock talks to the dongle every ~10 ms and the dongle gets a send slot every 10 ms. Ours polled with a repeat of
the last 0x24 report once a second (every 20 ms for 10 s after tunnel traffic); this most likely also explains why
the dongle releases keys it stops hearing about (it expects a packet at least every ~10 ms).
Stray keys: not explained from the image alone (no dongle firmware). Most likely the dongle's own tunnel handling
times out at stock's pace and repeats (B0 / B2 many times); what it then hands the host as key reports is unknown.
Fix to try: send stock's keep-alive instead of our polls, then repeat the probe with Notepad focused.
**Done 2026-12-18 (`rf24_keepalive_due`):** our polls are gone; we send stock's keep-alive (type 0, len 1, 00) after
10 ms with the queue empty and no tunnel reply going out. Diagnostics cmd 0x2F sub 2 (listen window) removed.

## Tunnel parked (2026-12-18, hardware)
Exchange log (cmd 0x2F sub 4: each exchange's TX payload bytes 1-6 and the dongle's answer) on 0xFBB3232F / 0x1CA8512D:
- our reply #1 -> the dongle answers **B0** again; reply #2 -> **B2**; 3x B7 -> B2 (possibly the dongle's ack payload
  lags one packet, as it must be loaded before our packet arrives);
- then the dongle answers **every** packet (keep-alives included) with B2 for ~1 s, goes silent ~15 ms (we hop
  channels; once it also dropped off USB and came back), then plain acks - and from then on **each of our packets is
  typed on the PC as a key**, endlessly, until the keyboard stops sending (switch to USB) or the dongle is replugged.
  The keys depend on our data: default `k`/`l` (0x0E/0x0F); with VIA version 0x0B and other timings `i`/`j`/`l`.
- Variant tried (RAM tunables, test build 0xC4A1CA9B): reply delay 5 ms, tunnel packets 10 ms apart, VIA version 0x0B
  (stock's), B2 after the end restarting the B7s: same failure. Stock's B7 build (0x200130C4) matches ours byte for byte
  (it also re-sets the access code and TX power before sending, no content change). The difference is not visible
  from the keyboard side, and the dongle firmware is not available (not in the vendor updater, not published; the
  dongle's USB update interface has no read command; its debug pins would need opening it).
- **Parked**: `RF24_TUNNEL` 0 (rf24.c): a B0 is an ack only. Checked on hardware (0xBB3711A7): a VIA probe on the dongle
  then gets no reply, the dongle sends the command once and goes straight back to plain acks, **no stray keys**.
  The settings page no longer offers the dongle. Host tests still build the tunnel (`-DRF24_TUNNEL=1`).

### Fn+R on hardware (2026-12-18, 0xBB3711A7)
- Fn+R was missing from the default keymap (the code handled 0x7F00 but no key sent it): added (gen_keymap.py, key 34).
- With the dongle plugged in and already paired: the 60 s search got **no answer** (~39,000 unanswered search packets),
  then the old pairing came back as designed.
- Dongle **unplugged, search started, dongle plugged in**: "2.4G PAIRED" at once. The dongle handed back the **same link
  ID** it had before: the ID belongs to the dongle, so stock's pairing stays valid. So a dongle answers searches only
  shortly after power-up (how long not measured). kb_id from the MAC sector was accepted.

## Pairing (only needed for a new dongle), emulated 2026-12-09
Whole exchange run on stock's code in `re/emu_pair.py` (from the search state on; the dongle's reply is built from
what the RX handler checks, not captured).

**Start.** Fn+R (USER00, action table 0x2001FFA8 case 0 at 0x200103DC) sets hold bit 0x80D73 bit 5; the hold task
(0x2001C79C) counts 0x80DC2 and, **in 2.4G mode after 60 ticks (~3 s)** (0x2001C8AC): saves the settings record
(0x8B000), calls 0x2001F610 / 0x20010178 (mode / indicator set-up), then 0x200100C0(7): boot reason 0x80DF0 = 7
and a restart. At boot (0x20009C5C) the search packet gets its IDs and **link state 0x80DFD = 1** (search).

**Search** (link task, state 1: TX power level from 0x9289E, then every send slot, same STX2RX send routine and
the same miss / hop rule as reports): fixed access code **0x4A5B6C71 + 0x55** (0x20013140), TPLL buffer 0x80B88
(DMA word 0x00400007, 24-byte payload, no CRC of its own):
```
02 57 10 02 | kb_id (4, LE, from 0x80C38) | mac_word (4, LE: mac0 mac1 mac2 0x02) | 00 x 12
```
- byte 2 is 0x10 in state 1 (0x80 in the image: state 0 is never used on this keyboard);
- `kb_id` = 0x80C38: 4 bytes the boot code reads from a flash calibration / UID area (0x20008462; exact source
  not pinned down, a stand-in in the emulator);
- `mac_word` = 0x80DF8 = (first 3 bytes of the MAC sector 0xFF000) | 0x02000000, the same word whose low two
  bytes go into every report block.

**Dongle's reply** (RX handler RAM 0x1B78, only in state 1; offsets in the RX buffer [dma word][len][payload]):
+5 = **0x03** (frame), +6 = **0x57**, +8 = **0x80**, word at **+0x15 = our mac_word** (else ignored: a reply for
another keyboard), word at **+0x11 = the new link ID**. Then: state **3** (linked) at once, 0x80E00 = link ID,
report queue emptied; if the ID differs from the stored one it goes to 0x819D0 and, **unless byte +0x0E = 0xAA**,
the 32-byte record 0x819D0 is written to **0xFB000** (0x2000FA00). The next report already goes out on the new
access code (`(id & 0xFFFFFF00) | 0x77` + `id & 0xFF`), e.g. for 0xA1B2C3D4: `0xA1B2C377` + `0xD4`.

**Record 0x819D0 / flash 0xFB000 (32 bytes):** +0 link ID (u32), +0x10..0x12 per-Bluetooth-slot bytes, +0x14
paired flag (1; a blank or bad sector is reset to 0 with flag 2, 0x2000A020), **+0x15 the Bluetooth slot** (Fn+Q/W/E
write 0/1/2 there; the "u16 = 1" read earlier was flag 1 + slot 0).

**Our firmware (2026-12-09, not yet tried on hardware):** Fn+R held 3 s in 2.4G mode searches for up to 60 s
(no restart; the R key blinks blue, the screen says 2.4G PAIRING / PAIRED / NOT FOUND); a reply goes straight to
linked and into **our record at 0xE4000** (approved 2026-12-09; `RF` 1 0, link ID, mac_word, kb_id, CRC-16), which
is read first at start-up; stock's 0xFB000 is only read (never written, RECOVERY.md rule 5). kb_id = bytes 4-7 of
the MAC sector. With no pairing at all the radio still starts, sends nothing, and Fn+R can pair.
After going back to stock firmware, stock still uses its own (old) pairing, so Fn+R there pairs it again.
Search time-out (2026-12-17): stock has none. Link state 0x80DFD is written only at boot, by the RX handler (reply)
and on a lost link, so the search ends only with a reply or the 60 s idle sleep (ours: 60 s). Open: whether the dongle
must be freshly plugged in to accept a search; what `kb_id` really is (the dongle only echoes `mac_word`, so any
stable 4 bytes should do); what 0xAA at +0x0E means (no save: perhaps "already paired").

### This keyboard's stored pairing (read over USB 2026-12-06, read only)
`44 33 22 11 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 00 00 00 00 00 00 00 00 00 00 00` (link ID replaced by an example)
- link ID (LE u32 at +0) **0x11223344** -> access code `77 33 22 11` + `44`
- u16 at +0x14 (0x819E4) = 1; stock writes 2 when it resets the record (0x2000A020), so 1 likely means "paired".

## Open questions
Closed 2026-12-06: radio set-up, header / DMA word (TPLL), long packet, ack wait (400 us, STX2RX), idle (no
keep-alive), link state at start-up (2), the u16 field (MAC bytes 0-1). Still open, not needed for a first test:
1. The 0x23 report: decoded 2026-12-17 (mouse keys, see the report table). Our firmware has no mouse keys in any
   mode, so it is only needed if they are added.
2. Pairing a new dongle: done (emulated, above); search time-out: none (above); the exact source of kb_id remains.
3. TX power: done 2026-12-17 (above). Power saving: stock's 2.4G main loop (RAM 0x8F5C, mode 0x80C0F = 1) runs its
   tasks back to back (link task 0x20012A74, VIA task, idle-sleep check 0x200144C0, scan, ...) with no sleep call in
   the loop itself, so most likely the CPU stays awake as in ours and the radio is only on for each STX2RX (not
   followed into every task).

## Plan once the protocol is known
Read the pairing at 0xFB000 (read only); set the radio up as above; send reports with the doubled block, wait for
the ack, hop as stock does; keep USB + OTA first as with Bluetooth. A first test needs only the stored pairing and
the keyboard report (type 0x24). Pairing anew would write a record in our own area (user approval), never 0xFB000.
