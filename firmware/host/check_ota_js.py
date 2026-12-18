"""Cases for the settings page's firmware installer (webui/ui/ota.js) against the Python flasher (flasher/m87flash.py).

    python firmware/host/check_ota_js.py      writes webui/ota_cases.json (git-ignored)

Then open the built page (python -m http.server 8765 --directory webui) and run in its console:
    await M87otaCheck()      -> {cases, failed: [...]}   (defined in device.js)

Each case: an image, the CRC-32 and count of every OTA report m87flash.py builds for it (the page must build the same
bytes), and whether the flasher would send it (the page must agree). Images: the release, the release with one
safety check broken at a time, random sizes.
"""
import base64
import json
import os
import random
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "flasher"))
import m87flash as F  # noqa: E402


def case(name, img):
    reps = F.build_ota_reports(img)
    blob = b"".join(r[1:] for r in reps)                 # the page sends the data after the report id
    ok = not (F.inspect_image(img).problems or F.recovery_problems(img))
    return {"name": name, "img": base64.b64encode(img).decode(), "n": len(reps), "crc": zlib.crc32(blob),
            "ok": ok, "imageCrc": int.from_bytes(img[-4:], "little")}


def main():
    rel = open(os.path.join(ROOT, "firmware", "release", "m87fw.bin"), "rb").read()
    cases = [case("release", rel)]
    body = rel[:-4]
    cases.append(case("release, CRC damaged", body + bytes([rel[-4] ^ 1]) + rel[-3:]))
    cases.append(case("release, a byte changed", rel[:0x1000] + bytes([rel[0x1000] ^ 0x80]) + rel[0x1001:]))
    i = rel.find(F.OTA_SAFE_MARKER)
    cases.append(case("no marker", F.fix_image(rel[:i] + b"X" + rel[i + 1:], False)))
    i = rel.find(F.OTA_DESCRIPTOR_SIG)
    cases.append(case("no updater descriptor", F.fix_image(rel[:i] + b"\0" + rel[i + 1:], False)))
    cases.append(case("not padded", F.fix_image(body[:-8], False)))
    rnd = random.Random(87)
    for n in (64, 100, 1000, 4097, 30000):
        b = bytearray(rnd.randbytes(n))
        b[0x20:0x24] = b"KNLT"
        b += F.OTA_DESCRIPTOR_SIG + F.OTA_SAFE_MARKER
        cases.append(case(f"random {n}", F.fix_image(bytes(b), True)))
    out = os.path.join(ROOT, "webui", "ota_cases.json")
    with open(out, "w") as f:
        json.dump(cases, f)
    print(f"wrote {out}: {len(cases)} cases ({sum(c['ok'] for c in cases)} the flasher would send)")


if __name__ == "__main__":
    main()
