"""The built-in lighting effects, now drawn as scenes (rgb_core.c rgb_builtin_scene), against the renderer from
before (ref/rgb_core_builtin_ref.c, frozen): every LED of every frame must be the same, over random settings, frame
times and key presses. Build first: firmware/host/build_sim.sh"""
import ctypes
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
EXT = "dll" if os.name == "nt" else "so"
NEW = ctypes.CDLL(os.path.join(HERE, "rgb_eq_new." + EXT))
REF = ctypes.CDLL(os.path.join(HERE, "rgb_eq_ref." + EXT))
N = 104
ZONE_LEDS = range(84, 104)


def settings(rnd):
    """kb_rgb_t (25 bytes) and kb_rgb2_t (64 bytes), random but valid"""
    r = bytearray(25)
    r[0] = 1
    r[1] = 1 if rnd.random() < 0.95 else 0
    r[2] = rnd.choice([0, 1, 2, 3, 4, 5, 6, 7])
    r[3], r[4] = rnd.randrange(256), rnd.choice([0, 255, rnd.randrange(256)])
    r[5] = rnd.choice([0, 1, 40, 128, 255, rnd.randrange(256)])
    r[6] = rnd.randrange(5)
    for z in range(3):
        r[8 + 3 * z] = rnd.choice([0, 0, 1, 2, 3, 4])
        r[9 + 3 * z], r[10 + 3 * z] = rnd.randrange(256), rnd.choice([255, rnd.randrange(256)])
    if rnd.random() < 0.7:                                  # LED places: as the board has them, or anything
        zone = {k: 3 for k in range(84, 89)} | {k: 2 for k in range(89, 96)} | {k: 1 for k in range(96, 103)}
    else:
        zone = {k: rnd.randrange(4) for k in ZONE_LEDS}
    for led, z in zone.items():
        k = led - 84
        r[17 + k // 4] |= z << (2 * (k % 4))
    if rnd.random() < 0.4:
        r[22:25] = bytes(rnd.randrange(256) for _ in range(3))
    r2 = bytearray(64)
    r2[0] = 1
    r2[1] = rnd.choice([255, 0, rnd.randrange(256)])
    r2[2], r2[3], r2[4] = rnd.randrange(256), rnd.randrange(256), rnd.choice([0, rnd.randrange(256)])
    r2[5] = rnd.choice([8, 100, rnd.randrange(8, 256)])
    r2[6] = rnd.randrange(256)
    for z in range(3):
        r2[8 + 3 * z] = rnd.choice([0, 0, rnd.randrange(256)])
        r2[9 + 3 * z] = rnd.randrange(6)
        r2[10 + 3 * z] = rnd.randrange(2)
    return bytes(r), bytes(r2)


def run_case(rnd, ms, frames=120):
    r, r2 = settings(rnd)
    a = ctypes.create_string_buffer(N * 3)
    b = ctypes.create_string_buffer(N * 3)
    for f in range(frames):
        ms += rnd.choice([1, 7, 16, 20, 20, 20, 33, 250])
        for _ in range(rnd.choice([0, 0, 0, 1, 2])):         # key presses (reactive, ripple)
            k = rnd.randrange(90)
            NEW.eq_press(k, ms)
            REF.eq_press(k, ms)
        NEW.eq_render(r, r2, ms, a)
        REF.eq_render(r, r2, ms, b)
        if a.raw != b.raw:
            bad = [i for i in range(N) if a.raw[3 * i:3 * i + 3] != b.raw[3 * i:3 * i + 3]]
            return ms, (r.hex(), r2.hex(), f, bad[:8], a.raw[3 * bad[0]:3 * bad[0] + 3].hex(), b.raw[3 * bad[0]:3 * bad[0] + 3].hex())
    return ms, None


def test_builtin_effects_as_scenes_match_the_old_renderer():
    assert NEW.eq_sizes() == REF.eq_sizes() == 25064
    rnd = random.Random(87)
    ms, frames = 1000, 0
    for case in range(400):
        ms, err = run_case(rnd, ms)
        frames += 120
        assert err is None, (case, err)
    print("    %d settings, %d frames: identical" % (400, frames))


def vectors(n=300):
    """random settings and the C converter's scene, for the settings page's copy (webui: M87sceneCheck())"""
    import json
    rnd = random.Random(870)
    out = []
    sc = ctypes.create_string_buffer(224)
    for _ in range(n):
        r, r2 = settings(rnd)
        NEW.eq_builtin(r, r2, sc)
        out.append({"r": r.hex(), "r2": r2.hex(), "scene": sc.raw.hex()})
    path = os.path.join(HERE, "..", "..", "webui", "scene_vectors.json")
    with open(path, "w") as f:
        json.dump(out, f)
    print("wrote", os.path.normpath(path), n, "cases")


if __name__ == "__main__" and "--vectors" in sys.argv:
    vectors()
    sys.exit(0)
if __name__ == "__main__":
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    failed = 0
    for t in tests:
        try:
            t(); print("ok  ", t.__name__)
        except AssertionError as e:
            failed += 1; print("FAIL", t.__name__, e)
    print(f"{len(tests) - failed}/{len(tests)} passed")
    sys.exit(1 if failed else 0)
