# M87 settings page

`m87-settings.html` is one offline file: open it in **Chrome or Edge** (or another Chromium browser) and click
**Connect**. Nothing needs installing, and no script runs outside the browser. The public repository serves the same
file as its GitHub Pages site (`docs/index.html`).

- **On the original firmware** (found by its CRC, `0xE8EEF457` = v1.0.0.7) the page offers only **Install the M87
  firmware** and sends nothing else.
- **On our firmware** (`firmware/`) it shows every card the keyboard's settings protocol has (`KB_CFG_PROTO`, 19 now);
  an older firmware gets the cards it supports and a note on the rest.

## Connecting
- **USB cable**: everything, including installing firmware, animations and the font pack.
- **Bluetooth**: once the keyboard is paired with the computer, Connect lists it too (Chrome on Windows names it
  "Unknown Device (320F:5055)"; the page accepts it when it answers like our firmware). Everything except firmware
  updates and screen animations (installing, factory restore and "From keyboard"), which need the cable:
  a frame is ~1,160 reports, so a full set over Bluetooth would take tens of minutes against ~2 by cable.
- **Not through the 2.4 GHz dongle** (parked 2026-12-18): the stock dongle forwards VIA commands to the keyboard but
  never accepted our firmware's replies, reset itself after ~1 s and then typed stray keys
  ([../docs/DONGLE_PROTOCOL.md](../docs/DONGLE_PROTOCOL.md), "Tunnel parked"). The page doesn't list the dongle.
  `m87-settings.html?via` still offers the keyboard's own USB VIA interface (the 0xF5 framing in
  `firmware/src/via_frame.h`), for testing.
- **Auto-connect** (on by default): once the browser has allowed the keyboard (one Connect click the first time), the
  page connects when it opens and when the keyboard is plugged in.
- `?demo` runs against a simulated keyboard; `?demo&stock` simulates one on the original firmware (the installer from
  start to end); `?demo&old` one on the release before the page's (the update notice);
  `?demo&nofonts` one without the screen fonts; `?demo&stock&kb=2` another keyboard; `?demo&stock&lost` an install after which the browser loses the keyboard.

Settings live in the keyboard, so a computer that can't run the page doesn't need it.

## Cards
- **Install the M87 firmware** (original firmware, by cable, switch on USB): writes the image in `firmware/release/`
  (built into the page; `release.json` says which), the same way the maker's updater does, then reconnects, checks
  that the new firmware runs and that its CRC matches, and installs the font pack. About a minute. The keyboard writes
  the new image into its other firmware slot and only switches after the last block checks out, so an interrupted
  install leaves the old firmware running. `ui/ota.js` is a port of `flasher/m87flash.py` and refuses what the flasher
  refuses (`firmware/host/check_ota_js.py`, then `await M87otaCheck()` in the console). **Firmware update** (bottom
  of the page) shows the running and the page's firmware and installs the page's over ours. When the keyboard runs
  an earlier release (the CRCs in `firmware/README.md` "History", built into the page), a notice at the top offers
  the update (by cable); **Not now** hides it until the keyboard or the page changes. A build not in that table (a
  test build, or newer than the page) only shows its CRC there. A new release needs its row at the end of that table,
  or `build.py` stops.
- If the browser loses the keyboard when it restarts after an install, the card asks for one more click (**Connect to
  finish**) and then goes on where it was: check, fonts, backup offer card.
- **Setup isn't finished** (red, at the top; also in the header): shown for as long as the keyboard lacks something, with
  a button that fixes it: the screen fonts, or a clock that was never set or is more than a day off.
- **Keymap**: a picture of the board, base and Fn layer. Click a key, or press it on the keyboard ("Select by
  pressing", on by default), then choose what it sends. Keys changed from stock and changes not yet sent are marked.
  The knob has three entries: press, turn left, turn right.
- **Knob**: presses per click (1-8; Windows moves the volume 2 per press) and direction.
- **Screen**: page (status pages 1-4 / animation 1 / animation 2), boot animation on/off, frame delay (0 = the
  animation's own), screen brightness (10 levels; Fn + knob on the keyboard by default), and the **Font pack** (the screen fonts' pixels, stored apart from the firmware: **Install** if the card says it's
  missing; the installer does it by itself). Fn+End / Fn+Home change the page on the keyboard too.
- **Screen builder**: up to 4 status pages on a 12 x 6 grid. Drag a widget from the strip onto the preview (or click it
  to place it in the first free spot), drag widgets to move them, drag the right / bottom edge or the corner to resize;
  places that are taken or too small turn red (panels and lines may overlap others). Widgets: clock, date, seconds
  ring, lock lights, WPM, keys today, WPM graph, connection, Win / Mac, battery, signal, text, panel, line. Click a
  widget for its options: font (Rounded, Seven-segment, IBM VGA, Jost, Nixie), colour slot, and per type 12-hour /
  seconds / colon colour, date format, ring number, which lock lights, battery percentage, signal dBm, custom text
  (A-Z 0-9 . , - / : %, 16 characters, 4 texts). Theme: presets (Midnight, Amber, Phosphor, Paper, Ocean, Sunset) or
  each of the 8 colours. The preview is the keyboard's own renderer (`ui/screen.js`, a copy of
  `firmware/src/lcd_status.c`, fonts from `ui/fonts.js`), so it shows the keyboard's pixels, with the keyboard's live
  state (lock lights, connection, battery, signal, WPM, keys today; command 0x2D, once a second). **Cancel** puts the
  saved layout back, **Show on keyboard** sends it without saving, **Save** stores it. **Keyboard clock**:
  the time the keyboard keeps, **Set from this computer**, and (on by default) setting it each time the page connects.
- **Animations**: the two animation pages and the boot animation from GIFs, animated WebP / PNG or a picture (the two
  animations share 69 frames, the boot animation has 50; a longer GIF is thinned out evenly and keeps its length), fill
  or fit, **Ends at** (cut frames off the end of the GIF: one that loops back to its start would otherwise end the boot
  animation on a picture like its first), a preview in the screen's own colours with **Pause / Play** and **Restart**
  (animations 1 and 2 loop as on the screen; the boot animation plays once and stays on its last frame, as the keyboard
  shows it), or **Make one with AI** (a prompt for a canvas draw function, **Loops** or **Plays once**: the second asks
  for a build-up that ends on its final picture, `const LOOP = false` gives the last frame t = 1; the code runs in a
  sandboxed worker with no access to the keyboard, the page or the network; pasting it, or **Preview**, plays it under the
  code box, and **Use as…** puts it in a slot once you like it). **Install on keyboard** in each slot writes and checks
  that slot's frames (about 1.7 s each); the keyboard keeps the other two. Animation 2 sits right after animation 1's
  frames, so a new animation 1 with another frame count reads animation 2 back and writes it again after it; the two
  share 69 frames with what the keyboard has (the page says how many fit). **From keyboard** in each slot reads back what the keyboard has in that slot (cable only; the other slots stay as they are). **Factory animations…** /
  **Original boot animation…** put the maker's back from a backup of the screen memory, so make one **before** your
  first install: **Back up default animations…** (or **Back up screen memory…** in the Backup card; 8 MB, about 2.5 min, read-only, cable only).
  The first install asks for one if this browser hasn't saved one yet.
  After the first firmware install a card at the top offers both backups (per keyboard, until saved or **Not now**).
  When a backup is read, a card at the top has its **Save file…** button (browsers may hold back a download that starts
  minutes after the click), and nothing counts as saved, or is replaced on the screen, before that. Or from Python: `python flasher/m87flash.py
  dump external backups/external_1.bin` (`pip install hidapi`); the files are the same. Same from the command line:
  `tools/m87anim.py`.
- **Long reads and writes** (firmware, fonts, animations, backups) show their progress right under the button that
  started them, and the result stays there; scroll away and the bar follows at the bottom of the window. One at a time.
- **RGB lighting**: a **preview** of the keyboard on top plays the card's settings, or with Custom the scene in the
  editor as it is typed or pasted, before anything is sent; it works without a keyboard. Click its keys, select it and
  type, or **Simulate typing** for the effects that react. It is the keyboard's own lighting code (`rgb_core.c` as
  WebAssembly), without the colour balance; a monitor's colours still differ from the LEDs'. On / off, effect (Solid, Breathe, Wave, Spiral, Reactive, Ripple, Stars, Custom), colour,
  saturation, brightness, speed, colour range, background under reactive / ripple / stars, ripple distance, fade,
  current cap (300 / 600 mA / off), colour balance. **Edge lights** and **Middle strip**: follow the keys, own colour,
  breathe or chase, with their own brightness, speed and direction. **Presets**: 8 kept on the keyboard (Fn+PgUp /
  PgDn). **Custom** plays one of 4 scenes: layers of effects on chosen keys and areas, written as JSON
  ([../docs/SCENES.md](../docs/SCENES.md)), started from any built-in effect, from **Ready-made…** (the repository's
  `scenes/` folder, built in) or described in your own words ("What do you want?" + **Copy AI prompt**; the prompt holds the whole format and also links
  `docs/SCENES.md` and every ready-made scene on GitHub, for an AI that can open web pages). **At
  start-up**: lighting played once at power-on, with **Preview**. Every change shows on the keyboard at once; Save
  keeps it, Cancel puts back what it showed before.
- **Key test**: how many keys the keyboard reads as held right now, the most at once since Reset (and which), and how
  many reached the computer (click the test box first). The keyboard side polls the debounced key state (command 0x25)
  every 30 ms while the card is on screen, so it shows every key, Fn and the knob press included. **Keys sent at once**
  switches n-key rollover (on by default) off and back on; a BIOS always gets 6 keys. **Computer**: Windows or Mac
  (Alt and the Windows key swap places; Fn+Tab on the keyboard). **Windows key**: Works or Locked (Windows mode only;
  Fn+Left Win on the keyboard; firmware protocol 20), and the WIN widget on the screen shows a padlock while locked.
- **Save** (each card) sends its part, the keyboard checks it (CRC and every value) and stores it in its
  own flash (0xE0000), then the page reads it back. **Reset all to stock** = the shortcut sheet
  ([../docs/STOCK_SHORTCUTS.md](../docs/STOCK_SHORTCUTS.md)); on the keyboard itself, hold Fn+Esc for 3 s.
- **Fn shortcuts** lists the Fn layer; **Backup** saves / loads everything as a file, and
  saves the two memory chips (**Back up screen memory…**, 8 MB: the maker's animations; **Back up keyboard memory…**,
  1 MB: the original firmware's settings and the calibration and Bluetooth address unique to the keyboard). Both only
  read (`firmware/src/dump.h`), over the cable, with our firmware (the original has no read-back); right after a
  firmware install the page offers both; **Recovery** explains safe mode
  and the way back to the original firmware; **Diagnostics** shows the stored record.

## Files
Everything the page exports is one format, `name.m87.json` (`{"format": "m87", "version": 1, "kind": "scene" |
"startup" | "settings", ...}`, [../docs/SCENES.md](../docs/SCENES.md) "Files"). Every **Import…** reads any of them
(and the older `.m87scene.json` and settings files), says what the file holds and what will happen, and uses it only
on OK. Settings backups carry the keymaps, knob, screen and lighting (not the LED places, which belong to the board).

## Browsers
WebHID (USB access from a page) exists only in Chromium browsers on computers. **Firefox and Safari don't have it**,
so the page shows a red banner there instead of connecting. A company policy can also switch WebHID off in Chrome or
Edge; the banner says so. Opening the file from disk works; if a browser refuses that, serve the folder
(`python -m http.server 8765 --directory webui`) and open `http://localhost:8765/m87-settings.html`.

## Building
```
python webui/rgb/build.py      # only after a change to the lighting code: rgb_core.c -> ui/rgb.wasm (needs zig)
python webui/build.py          # ui/ + the vendored kit + firmware/release/ -> m87-settings.html
```
Don't edit `m87-settings.html` itself: `firmware/host/test_cfg.py` fails when it isn't built from the current sources.
`ui/body.html`, `ui/device.js`, `ui/device.css` are this page, plus `ui/screen.js` (the status-page renderer),
`ui/ota.js` (the installer) and `ui/fonts.js` (generated by `firmware/host/gen_font.py`, do not edit); `ui/kit/` is a
vendored copy of the device-web-ui kit and `tools/embed_ui.py` its page builder. `build.py` checks the release image
against `release.json` and the flasher's rules, and builds `scenes/*.m87scene.json` in as Ready-made. The stock defaults
for `?demo` come from `firmware/host/gen_keymap.py` at build time; the real keyboard's defaults are always read from
the keyboard. The protocol is described in `firmware/src/kb_cfg.h`.

Console checks (open the page, then in DevTools): `M87parity()` (renderer vs. firmware cases from
`firmware/host/check_parity.py`), `M87sceneCheck()` (scenes), `await M87otaCheck()` (installer).

**When something fails.** If the browser lists the keyboard but can't open it, a card at the top explains why for that
system (ChromeOS, Linux with the udev command, or another program using it). If AI-written animation code or a lighting
scene has an error, **Copy fix request** copies the error, the AI's answer and the full instructions to paste back.
