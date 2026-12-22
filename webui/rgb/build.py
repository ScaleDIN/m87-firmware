"""Build webui/ui/rgb.wasm: the keyboard's lighting code for the page's lighting preview. Needs zig (its clang).

    python webui/rgb/build.py            then python webui/build.py

rgb.wasm.src keeps a hash of the sources it was built from: webui/build.py refuses the page when they changed since.
"""
import hashlib
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SRC = os.path.join(ROOT, "firmware", "src")
OUT = os.path.join(ROOT, "webui", "ui", "rgb.wasm")
FILES = [os.path.join(HERE, "rgb_wasm.c")] + [os.path.join(SRC, f) for f in
         ("rgb_core.c", "rgb_layout.c", "rgb_core.h", "rgb_layout.h", "kb_core.h")]


def source_hash():
    h = hashlib.sha256()
    for f in FILES:
        h.update(open(f, "rb").read().replace(b"\r\n", b"\n"))
    return h.hexdigest()


def load():
    """The built module, checked against the sources (webui/build.py)."""
    assert open(OUT + ".src", encoding="ascii").read().strip() == source_hash(), \
        "webui/ui/rgb.wasm is older than the lighting code: run python webui/rgb/build.py"
    return open(OUT, "rb").read()


if __name__ == "__main__":
    subprocess.run(["zig", "cc", "-target", "wasm32-wasi", "-mexec-model=reactor", "-std=c99", "-Os", "-Wall", "-Wextra",
                    "-Werror", "-s", "-I", SRC, "-o", OUT, *[f for f in FILES if f.endswith(".c")]], check=True)
    with open(OUT + ".src", "w", encoding="ascii", newline="\n") as f:
        f.write(source_hash() + "\n")
    print(f"wrote {OUT} ({os.path.getsize(OUT)} bytes)")
