# M87 keyboard firmware

**Open replacement firmware for the M87 keyboard, installed from your browser in one click.**

The M87 is a 75 % keyboard with a knob, a 240×135 colour screen, RGB lighting, and USB, Bluetooth and a 2.4 GHz
dongle (Telink TLSR9511 inside, USB ID 320F:5055). This firmware keeps everything the keyboard does and adds a
settings page that runs in Chrome or Edge, with nothing to install.

**[Install it from your browser →](https://scaledin.github.io/m87-firmware/)** (Chrome or Edge, keyboard on the cable)

- **Keymap editor**: base and Fn layer, the knob (press and both turns), picked by pressing the key. Backups to a
  file, and Fn+Esc (hold 3 s) puts the stock layout back.
- **Status screen you lay out yourself**: up to 4 pages on a 12×6 grid. Clock and date (from the keyboard's own
  clock chip), lock lights, typing speed and a 30-minute graph, keys today, battery, connection and signal
  strength, your own text. Five fonts and colour themes. The page previews the keyboard's exact pixels.
- **Your own animations**: drop in a GIF or video for the two animation slots and the boot animation, or describe
  one to an AI and paste its code.
- **RGB lighting**: the stock effects plus wave, spiral, reactive, ripple, stars, heatmap and more, the side
  strips and the middle strip as their own zones, presets on Fn+PgUp/PgDn, and layered custom scenes you can
  share as files (a few ready-made ones are built in).
- **Bluetooth** with three hosts (Fn+Q/W/E, hold 3 s to pair), **2.4 GHz** with the keyboard's own dongle
  (Fn+R pairs), n-key rollover over USB and 2.4 GHz, deep sleep on battery like stock.
- **VIA** works too (usevia.app).

## Installing

1. Plug the keyboard in **by cable** and set its switch to **USB**.
2. Open **https://scaledin.github.io/m87-firmware/** in Chrome or Edge and click **Connect**. Pick the M87 in
   the browser's list.
3. The page sees the original firmware and offers **Install firmware**. Click it. It takes about a minute. The
   keyboard restarts, the page checks that the new firmware runs, then installs the screen fonts by itself.

Keep the cable in and the page open while it runs. If it's interrupted anyway, nothing is lost: the keyboard
writes the new firmware into its second firmware slot and only switches to it after the last block checks out,
so until then it keeps running the firmware it had. Unplug it, plug it back in, and click Install again.

Firefox and Safari can't talk to USB devices from a page (no WebHID), so use Chrome or Edge, on Windows, macOS
or Linux.

**Chromebooks:** do the first install on another computer. ChromeOS blocks web pages from the original firmware's
update channel, because it shares a USB interface with the keyboard and mouse input. Once this firmware is on, the
settings page and updates should work from a Chromebook over the cable, but probably not over Bluetooth (not tested yet).

**Linux:** most systems keep web pages away from keyboards until you allow it (not tested yet). If the page can't open the
keyboard, run this once, then plug the keyboard in again. It lets programs you run talk to the keyboard directly,
which includes reading its keys.

```
printf '%s\n' 'KERNEL=="hidraw*", ATTRS{idVendor}=="320f", ATTRS{idProduct}=="5055", TAG+="uaccess"' 'KERNEL=="hidraw*", KERNELS=="0005:320F:5055.*", TAG+="uaccess"' | sudo tee /etc/udev/rules.d/70-m87.rules && sudo udevadm control --reload-rules && sudo udevadm trigger
```

**Which keyboards:** the page installs only onto the original firmware **v1.0.0.7** (the one the maker's
*M87 Firmware Update* tool ships). It has been tested on one keyboard so far. A keyboard with another original
version is refused rather than guessed at: please open an issue with what the page says.

## Going back to the original firmware

Run the maker's **M87 Firmware Update** tool and click Start, as for any update. It works the same with this
firmware installed: the firmware keeps the keyboard's updater exactly as stock has it, and the page and the
flasher refuse any image that doesn't (see [RECOVERY.md](RECOVERY.md)). The original firmware finds its own
settings and pairings where it left them: this firmware stores its settings in a part of the flash stock never
uses.

There's a **safe mode** too: hold **Esc** while plugging the keyboard in. Typing is off, but the settings page and
the updater still work, so bad settings or a bad animation can always be fixed.

## Settings page

The page is the same file with or without the installer:
[docs/index.html](docs/index.html), or `webui/m87-settings.html` in the source. It works over the cable and over
Bluetooth, not through the 2.4 GHz dongle. Settings live in the keyboard, so you only need the page to change
them. Open `?demo` to look around without a keyboard.

## Building from source

Windows, Telink's SDK and GCC 7.4 toolchain: [docs/SETUP.md](docs/SETUP.md). Then

```
tools/build_fw.sh --ble                                   # build/fw_ble/m87fw_ota.bin
python flasher/m87flash.py flash build/fw_ble/m87fw_ota.bin  # needs pip install hidapi
python webui/build.py                                     # the settings page, with firmware/release/ built in
```

[firmware/README.md](firmware/README.md) describes every part, the settings protocol and the tests;
[HARDWARE_MAP.md](HARDWARE_MAP.md), [SCREEN_FORMAT.md](SCREEN_FORMAT.md), [FIRMWARE_NOTES.md](FIRMWARE_NOTES.md)
and [docs/DONGLE_PROTOCOL.md](docs/DONGLE_PROTOCOL.md) what we found out about the keyboard. The rules every image
must follow so the original can always go back on are in [RECOVERY.md](RECOVERY.md); the flasher and the page
check them before sending a single byte.

The documents sometimes name `re/` (the disassembly of the original firmware), `extracted/` and `flasher/stock/`
(the maker's firmware and updater) and `backups/` (flash dumps of one keyboard). Those aren't published: they are the
maker's files or hold one keyboard's own data. Make your own backup of the screen memory before replacing the
animations: `python flasher/m87flash.py dump external backups/external_1.bin` (read-only, 8 MB).

## Licences

This project: MIT ([LICENSE](LICENSE)). The firmware links Telink's BLE SDK (Apache License 2.0). Screen fonts:
True LCD NGE (CC BY-SA 3.0), PxPlus IBM VGA 8x16 by VileR (CC BY-SA 4.0), Jost (SIL OFL 1.1); their licences
are in [firmware/host/fonts/](firmware/host/fonts/).

Not affiliated with the keyboard's maker. Use at your own risk; the recovery path above is there for a reason.
