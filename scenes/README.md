# Lighting scenes to share

Each `*.m87scene.json` (or `*.m87.json` of kind `scene`, what the page exports now) here is one custom lighting scene for the M87 (firmware v0.12, settings protocol 18 or later),
in the format described in [docs/SCENES.md](../docs/SCENES.md):

```json
{ "format": "m87-scene", "version": 1, "name": "Heatmap", "layers": [ ... ] }
```

**Use one:** open the settings page (`webui/m87-settings.html`) in Chrome or Edge, connect the keyboard, choose the RGB
effect **Custom** and a scene slot, then **Import…** the file (or pick it from **Ready-made…**: every file in this
folder is built into the page) and press **Show on keyboard** or **Save scene**.

**Share one:** write or change a scene in the editor (or **Start from a built-in…**), press **Export…**, and pass the
file on. It holds only lighting (which LEDs, effects, colours, timing): nothing that runs code on the keyboard.

**Add one here:** put the exported file in this folder and run `python webui/build.py`; the page lists it under
Ready-made, and its check (`M87sceneCheck()` in the page's console) compiles it.

| file | what it does |
|---|---|
| `aurora` | slow green-teal wave, pale sparkles, the edges breathing purple in turn |
| `knight-rider` | red scanners sweeping the F-row and the bottom row against each other, edges and strip too, red keypresses |
| `deep-ocean` | blue spiral currents, pale cyan ripples from each keypress, a light circling the edge ring |
| `synthwave` | purple board, magenta-to-orange sunset across the top rows, neon pink keypresses, cyan edges in turn |
| `heatmap` | each key from blue (not pressed lately) to red (your most pressed key), 20-minute memory |
| `heatmap-wpm` | the heatmap, plus typing speed: both edges fill bottom-up green to red as a bar graph, the middle strip glows blue (idle) to red (100 WPM); needs the `wpm` effect (firmware with layer effect 10) |
