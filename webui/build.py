"""Build the M87 settings page: webui/ui/ (+ the vendored kit) -> webui/m87-settings.html, one offline file.

    python webui/build.py            (also run by firmware/host/test_webui.py, which checks the file is current)

The page talks to the keyboard over WebHID, so it isn't served by the device: open the HTML file in Chrome or
Edge. The simulated keyboard used by ?demo gets the stock defaults from firmware/host/gen_keymap.py.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))
sys.path.insert(0, os.path.join(ROOT, "firmware", "host"))
import embed_ui  # noqa: E402  (vendored from the device-web-ui skill)
import gen_keymap  # noqa: E402

OUT = os.path.join(HERE, "m87-settings.html")


def render():
    html, version = embed_ui.build_html(os.path.join(HERE, "ui"))
    l0, l1 = gen_keymap.layers()
    marker = "/*DEFAULTS*/[]"
    assert html.count(marker) == 1
    html = html.replace(marker, "[" + ",".join(str(v) for v in l0 + l1) + "]")
    # key index -> LED number (stock's table, firmware/src/rgb_layout.c), for the custom scenes' key names
    import re
    lay = open(os.path.join(ROOT, "firmware", "src", "rgb_layout.c"), encoding="utf-8").read()
    keyled = [int(v) for v in re.search(r"rgb_led_of_key\[\d+\] = \{([^}]*)\}", lay).group(1).replace(",", " ").split()]
    marker = "/*KEYLED*/[]"
    assert html.count(marker) == 1
    html = html.replace(marker, "[" + ",".join(str(v) for v in keyled) + "]")
    # ready-made scenes: every scenes/*.m87scene.json (format m87-scene 1) and scenes/*.m87.json (format m87 1, kind
    # scene: what the page exports), by file name (docs/SCENES.md "Files")
    import glob, json
    files = sorted(glob.glob(os.path.join(ROOT, "scenes", "*.m87scene.json")) + glob.glob(os.path.join(ROOT, "scenes", "*.m87.json")),
                   key=lambda f: os.path.basename(f))
    scenes = []
    for f in files:
        sc = json.load(open(f, encoding="utf-8"))
        ok = (sc.get("format") == "m87-scene" or (sc.get("format") == "m87" and sc.get("kind") == "scene")) and sc.get("version") == 1
        assert ok and isinstance(sc.get("layers"), list), (f, sc.get("name"))
        scenes.append({"format": "m87-scene", "version": 1, "name": sc.get("name"), "layers": sc["layers"]})
    marker = "/*SCENES*/[]"
    assert html.count(marker) == 1
    html = html.replace(marker, json.dumps(scenes, separators=(",", ":")).replace("</", "<\\/"))
    marker = "/*SCENEFILES*/[]"                   # their file names, for the AI prompt's links to the public repository
    assert html.count(marker) == 1
    html = html.replace(marker, json.dumps([os.path.basename(f) for f in files]))
    import base64
    marker = "/*FONTPACK*/''"                     # the font pack, installed from the Screen card (font_pack.h)
    assert html.count(marker) == 1
    pack = open(os.path.join(ROOT, "firmware", "src", "lcd_font_pack.bin"), "rb").read()
    html = html.replace(marker, "'" + base64.b64encode(pack).decode() + "'")
    # the keyboard's lighting code for the lighting preview (webui/rgb/build.py; refused when older than its sources)
    import importlib.util
    spec = importlib.util.spec_from_file_location("rgb_build", os.path.join(HERE, "rgb", "build.py"))
    rgb_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(rgb_build)
    marker = "/*RGBWASM*/''"
    assert html.count(marker) == 1
    html = html.replace(marker, "'" + base64.b64encode(rgb_build.load()).decode() + "'")
    # the firmware the page installs (Firmware card): firmware/release/, checked here with the Python flasher's own
    # rules, so the page can never carry an image the flasher would refuse (RECOVERY.md)
    rel = json.load(open(os.path.join(ROOT, "firmware", "release", "release.json"), encoding="utf-8"))
    img = open(os.path.join(ROOT, "firmware", "release", rel["file"]), "rb").read()
    sys.path.insert(0, os.path.join(ROOT, "flasher"))
    import m87flash  # noqa: E402
    info = m87flash.inspect_image(img)
    bad = info.problems + m87flash.recovery_problems(img)
    assert not bad, bad
    assert not m87flash.is_stock(img), "the page never carries the original firmware"
    assert len(img) == rel["size"] and info.crc_stored == int(rel["crc"], 16) and m87flash.sha256(img) == rel["sha256"], \
        "firmware/release/release.json doesn't describe the image next to it"
    marker = "/*FIRMWARE*/''"
    assert html.count(marker) == 1
    html = html.replace(marker, "'" + base64.b64encode(img).decode() + "'")
    marker = "/*FWINFO*/{}"
    assert html.count(marker) == 1
    html = html.replace(marker, json.dumps({k: rel[k] for k in ("version", "date", "size", "crc", "notes")}).replace("</", "<\\/"))
    # earlier releases (firmware/README.md "History": | version | date | what | `CRC` |), so the Firmware card can name
    # the build a keyboard runs and say this page's is newer; test builds aren't listed and stay "unknown"
    hist = open(os.path.join(ROOT, "firmware", "README.md"), encoding="utf-8").read()
    old = [{"v": m.group(1), "crc": int(m.group(2), 16)}
           for m in re.finditer(r"^\| \**([0-9][^|*]*?)\**\s*\|[^|]*\|[^|]*\| \**`0x([0-9A-Fa-f]{8})`\** \|$", hist, re.M)]
    assert old and old[-1]["crc"] == int(rel["crc"], 16), \
        "firmware/README.md History must end with the release in firmware/release/ (" + rel["version"] + ")"
    marker = "/*FWOLD*/[]"
    assert html.count(marker) == 1
    html = html.replace(marker, json.dumps(old[:-1], separators=(",", ":")))
    # the status-page renderer for the screen builder: fonts.js (generated by firmware/host/gen_font.py) and
    # screen.js (the copy of lcd_status.c), as their own script before the kit's; ota.js (the installer's protocol)
    lib = "\n".join(open(os.path.join(HERE, "ui", f), encoding="utf-8").read() for f in ("fonts.js", "screen.js", "ota.js"))
    tag = '<script id="kitjs">'
    assert html.count(tag) == 1
    html = html.replace(tag, '<script id="m87screen">' + lib + '</script>\n' + tag, 1)
    # CSP: no network for the page ('self' only for the parity check) and no other scripts; the AI animation code
    # runs in a sandboxed frame's worker with its own, stricter policy (device.js anRun); wasm-unsafe-eval: the lighting preview's module, built in
    csp = ('<meta http-equiv="Content-Security-Policy" content="connect-src \'self\'; script-src \'self\' '
           '\'unsafe-inline\' \'wasm-unsafe-eval\'; worker-src blob:; object-src \'none\'; base-uri \'none\'; form-action \'none\'">')
    return html.replace("<head>", f"<head><!-- built by webui/build.py, device-web-ui kit v{version} -->{csp}", 1)


if __name__ == "__main__":
    text = render()
    if "--check" in sys.argv:
        sys.exit(0 if open(OUT, encoding="utf-8").read() == text else 1)
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"wrote {OUT} ({len(text)} bytes)")
