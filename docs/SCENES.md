# Lighting scenes (firmware v0.8; built-ins as scenes, phase: v0.12, settings protocol 18)

A scene is up to **8 layers**, drawn bottom to top. Each layer lights a set of LEDs (keys, areas, edge lights) with its
own effect and settings. The keyboard keeps **4 scenes**; the RGB effect **Custom** plays the chosen one. Scenes are
written as JSON on the settings page (RGB lighting card → Custom). The page checks the JSON, explains any error, and
sends it to the keyboard (**Show on keyboard** = live only, **Save scene** = kept in flash).

## Built-in effects are scenes too
Since v0.12 the firmware draws every built-in effect (Solid ... Stars, with the edge zones' own modes) by turning the
RGB card's settings into a scene each frame (`rgb_builtin_scene` in firmware/src/rgb_core.c), the way AeroLights' built-in
screens are written in its own screen language. So any built-in look can be taken as a starting point:
**Start from a built-in…** in the Custom editor puts the chosen effect, with the card's colours, zones and settings, into
the editor as JSON. Shown on the keyboard unchanged it looks exactly like the built-in effect; then change anything.
Checked: `firmware/host/test_rgb_scene.py` compares the new renderer with a frozen copy of the old built-in one over
48,000 frames of random settings and key presses (identical), and the page's copy of the converter and its JSON are
checked against the C one byte for byte (`M87sceneCheck()` in the page, vectors from `test_rgb_scene.py --vectors`).

## Files: one format for everything (page, December 2026)
Everything the page exports is one kind of file, `name.m87.json`:
`{"format": "m87", "version": 1, "kind": ..., "name": ..., ...}`. Kinds:

| kind | made by | holds |
|---|---|---|
| `scene` | Custom editor, **Export…** | `layers`, exactly as in the editor |
| `startup` | RGB card, At start-up, **Export…** | `plays` (`nothing`, `wipe`, `ripple`, `rainbow`, `chase`, `scene`), `length` (seconds 0.5-10, or `"screen"`), `skip_after_wake`, and for `scene` the `scene` itself (`{name, layers}`), so it plays on any M87 |
| `settings` | Backup, **Save to file** | keymap (`base`, `fn`), knob, screen settings and pages, `kb_flags`, and `lighting` (`rgb`, `rgb2`: the RGB card's bytes, base64) |

Every **Import…** (Backup's **Load from file…**, the Custom editor's, At start-up's) reads any of them, and also the older
files: `m87-scene` version 1 (`.m87scene.json`), `m87-settings` version 1 and plain `{name, layers}` JSON (an AI's
reply). The page first says what the file is and what will happen, for example *"aurora.m87scene.json: lighting scene
"Aurora", 3 layers (wave, stars, breathe). Put it into the scene editor for scene 1?"*, and uses it only on OK:
- a scene goes into the Custom editor (nothing is sent until **Show on keyboard** / **Save scene**);
- a start-up lighting sets At start-up (live; the RGB card's **Save** keeps it); one that plays a scene asks which of
  the 4 scene places to put the scene in, and saves it there;
- a settings backup goes into the page (**Save everything** sends it); its lighting shows at once (the RGB card's
  **Cancel** undoes it); this keyboard's LED places stay, and what older firmware doesn't know is left off.

A file of a newer version or of a kind the page doesn't know is refused with a note to get the newer page; anything
else wrong is named (bad JSON, another program's file, a scene the compiler refuses). The repo's [scenes/](../scenes/)
folder holds ready-made scenes (as `m87-scene` files), built into the page's **Ready-made…** list by `webui/build.py`
(as AeroLights builds its own screens in). The files hold only settings data: the keyboard interprets it, no code from
them runs there.

## At start-up (firmware protocol 19)
Lighting played once when the keyboard starts, then faded into the normal lighting over its last part (up to 0.6 s).
RGB card, **At start-up**: **Plays** nothing, *Wipe across* (a band of the card's colour sweeps left to right, the
lighting behind it), *Ripple from Space* (a ring of the colour spreads from Space, the lighting inside it), *Rainbow
fill* (a turning rainbow fills the board left to right, then fades into the lighting), *Edges chase in* (the edge ring
lights LED by LED, then the keys fade in) or one of the 4 scenes from its start; **For** 0.5-10 s or as long as the
screen's boot animation (3 s when the screen plays none); **After sleep**: *Skips it* plays it only when the keyboard is
switched on or plugged in, not when it wakes from Bluetooth / 2.4 GHz sleep (waking restarts the firmware).
**Preview** plays it now. It plays only with the lights on, after USB and the updater are up, never in safe mode, and
under the current cap like any frame.
Stored: rgb2 bytes 1041 (0 off, 1-4 scene, 5 wipe, 6 ripple, 7 rainbow, 8 chase), 1042 (tenths of a second, 0 = the
screen's), 1043 (bit0 skip after wake). Command `0x2E` plays it now: reply `[status: 0 playing, 1 safe mode, 2 none
set / lights off][length ms u16]`.

## Writing one with your own AI
On the settings page press **Copy AI prompt**, paste it into ChatGPT, Claude or any other AI, and add what you want,
for example: *"Esc red, F1–F4 orange, ripples in light blue on the typing keys over a dark blue board, the left edge
a red Knight Rider scanner."* Paste the AI's JSON reply into the box and press **Show on keyboard**. The prompt holds
the whole format below plus every key name, so the AI doesn't have to guess.

## Format
```json
{ "name": "Example", "layers": [
  { "area": "typing", "effect": "ripple", "colour": "#40a0ff", "background": "#000814",
    "background_brightness": 15, "distance": 15, "fade": 0.8 },
  { "keys": ["Esc"], "effect": "solid", "colour": "red" },
  { "keys": ["F1-F4"], "effect": "solid", "colour": "orange" },
  { "area": "left", "effect": "breathe", "colour": "purple" },
  { "area": "right", "effect": "breathe", "colour": "purple", "phase": 0.5 },
  { "area": "strip", "effect": "chase", "colour": "cyan", "path": "ring", "reverse": true }
] }
```

| field | meaning |
|---|---|
| `keys` | key names (`Esc`, `F1`, `A`, `1`, `Space`, `Left Shift`, `Page Up`, ... ; aliases like `bksp`, `del`, `pgdn`, `lshift` work), ranges `F1-F4`, `1-5`, `A-F` (alphabetical), `Q-P` (along a row), edge LEDs `left1`-`left7` and `right1`-`right7` (top to bottom), `strip1`-`strip5` (left to right), any LED by number `led0`-`led103` |
| `area` / `areas` | `all` (LEDs 0-102), `keys`, `letters`, `numbers`, `frow`, `symbols`, `typing`, `mods`, `nav`, `arrows`, `row0`-`row5`, `left`, `right`, `strip`, `edges`; combine with `keys` (added) and `except` |
| `except` | keys / areas to leave out |
| `effect` | `solid`, `breathe`, `wave`, `spiral`, `reactive`, `ripple`, `stars`, `scanner` (bouncing light with a fading trail), `chase` (a light running round in a loop), `heatmap` (each key coloured by how often it was pressed lately, see below), `wpm` (typing speed as a meter, see below) |
| `colour` | `#rrggbb`, a name (red, orange, amber, yellow, lime, green, teal, cyan, sky, blue, indigo, purple, violet, magenta, pink, white, warm white), or exact `hsv(h, s)` with hue and saturation 0-255 |
| `brightness` | 0-100, decimals allowed (default 100); scaled by the RGB card's brightness unless `fixed_brightness` |
| `fixed_brightness`, `fixed_background` | `true`: the layer's / its background's brightness as given, whatever the RGB card's brightness (the built-ins' edge zones with their own brightness, and the backgrounds, are written this way) |
| `speed` | 1-5 (default 3) |
| `phase` | 0-1 (default 0): shifts the layer's cycle by that part of a period (breathe, wave, spiral, scanner, chase). Two breathing layers at 0 and 0.5 take turns. No effect on reactive, ripple, stars (they follow key presses and chance) |
| `colour_range` | wave / spiral / stars: 0-100 (100 = whole rainbow / any colour) |
| `background`, `background_brightness` | reactive / ripple / stars / scanner / chase: the colour between flashes (default dark) |
| `see_through` | `true`: those effects show the layers below instead of their background |
| `fade` | seconds a flash / trail takes to fade, 0.15-3.21 |
| `distance` | ripple: how far rings spread, in keys (2-64, quarters allowed) |
| `direction` | scanner / chase: `auto`, `across`, `down`, `chain` |
| `path` | chase: `loop` (round the layer's own LEDs, default) or `ring` (round the whole edge ring, as the built-in edge Chase: only the layer's LEDs light up, the tail dims before the brightness curve, no background) |
| `reverse` | chase with `path: ring`: the other way round; wpm bar: fill from the other end |
| `max_wpm` | wpm: full scale, 10-250 (default 100) |
| `fill` | wpm: `bar` (default), `centre`, `glow` |

**Heatmap** (v0.12): the keyboard counts every key press (in RAM, from power-on) and lets the counts fade with a
half-life set by `speed`: 1 = 60 min, 2 = 20 min, 3 = 5 min, 4 = 1 min, 5 = 15 s (several heatmap layers share the first
one's). Each key of the layer is drawn between `background` / `background_brightness` (never pressed lately) and
`colour` / `brightness` (the layer's most pressed key), hue, saturation and brightness in a straight line, so
`"background": "hsv(170, 255)"` (blue) to `"colour": "hsv(0, 255)"` (red) runs through green and yellow; LEDs that
aren't keys stay at the background. Example:
`{ "area": "keys", "effect": "heatmap", "colour": "hsv(0, 255)", "background": "hsv(170, 255)", "background_brightness": 40, "speed": 2 }`

**WPM meter** (v0.12, layer effect 10): typing speed in words per minute (5 key presses = 1 word, every key counts)
as a meter, full at `max_wpm`. The keyboard keeps a running average (in RAM) whose time constant is set by `speed`:
1 = 10 s, 2 = 5 s, 3 = 3 s, 4 = 2 s, 5 = 1 s (lower follows the typing more calmly, higher jumps with each burst).
`fill`:
- `bar` (default): the layer's LEDs light up in order like a bar graph, the last one partly lit; order by `direction` as
  scanner (the edge LEDs run top to bottom, so `"reverse": true` fills them from the bottom up). Lit LEDs take `colour`,
  its hue running *down* across the full bar by `colour_range` (default 0: one colour; green `hsv(85, 255)` with
  `"colour_range": 33.33` ends red); unlit LEDs show `background` (or the layers below with `see_through`).
- `centre`: the same, growing from the middle out to both ends (the 5-LED strip lights its middle LED first).
- `glow`: every LED one colour, `background` / `background_brightness` when idle to `colour` / `brightness` at full
  scale, in a straight line of hue, saturation and brightness, as heatmap.

Example (the edges as bars from the bottom, the strip as a glow):
`{ "area": "left", "effect": "wpm", "colour": "hsv(85, 255)", "colour_range": 33.33, "reverse": true, "max_wpm": 100 }`,
`{ "area": "strip", "effect": "wpm", "fill": "glow", "colour": "red", "background": "blue", "background_brightness": 30 }`.
Stored: `dist` = full scale WPM, flags bit5 (ring) = centre, bit7 = glow (wpm only).

The page writes JSON from a scene so that it compiles back to the very same bytes (fields at their defaults are left
out; colours that don't come back exactly from `#rrggbb` are written as `hsv(h, s)`).

## Brightness (changed in v0.12)
The RGB card's brightness is folded into each layer's brightness (layer × card / 255) before the brightness curve, as
the built-in effects always did; before v0.12 a scene was drawn at full and then scaled linearly. A dimmed scene now
dims like a built-in colour. Stars pick their LED by LED number (any LED of the layer, as before, at random).

## On the keyboard (firmware/src/rgb_core.h, rgb_preset.h)
224 bytes per scene: name (15), layer count, 8 × 26-byte layers (104-bit LED mask + effect, hue, saturation,
brightness, speed, range, background hue / saturation / brightness, distance, fade, flags, phase). Flags: bit0
see-through, bits1-2 direction, bit3 fixed brightness, bit4 fixed background, bit5 ring path, bit6 reverse. Stored with
the presets in 0xE2000-0xE3FFF (record version 5; version 4 records with 216-byte scenes load with phase 0). USB:
`0x2A` read, `0x2B` write (staged), `0x2C` apply (CRC-checked, live, saved when asked); before protocol 18 the same with
216 bytes and 25-byte layers (the page converts). The firmware only interprets this data; no code from a scene runs on
the keyboard.
