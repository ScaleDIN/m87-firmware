"""Host tests for firmware/src/via_frame.c: settings commands in pieces inside VIA's 32-byte packets (the 2.4 GHz
dongle's tunnel, or USB interface 4). Build first: firmware/host/build_sim.sh

host_send() below is the host side as the settings page does it (webui/m87-settings.html, class ViaDev)."""
import ctypes
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
lib = ctypes.CDLL(os.path.join(HERE, "via_frame_sim.dll" if os.name == "nt" else "via_frame_sim.so"))
ID = 0xF5


def pkt(op, data=b""):
    return bytes([ID, op]) + bytes(data) + bytes(30 - len(data))


def dev(rep, run=None):
    """one VIA packet into the keyboard; run(cmd64) -> 64-byte reply / None / 'refused' plays the command"""
    buf = ctypes.create_string_buffer(rep, 32)
    cmd = ctypes.create_string_buffer(64)
    if lib.via_frame_in(buf, cmd):
        r = run(cmd.raw) if run else None
        if r == "refused":
            lib.via_frame_answer(buf, None, 3)
        else:
            lib.via_frame_answer(buf, r, 0)
    return buf.raw


def host_send(cmd, payload, run):
    """the page's side: message [cmd][len][payload] in 30-byte pieces, then reply pieces until the last"""
    msg = bytes([cmd, len(payload)]) + bytes(payload)
    pieces = [msg[i:i + 30] for i in range(0, len(msg), 30)]
    for i, p in enumerate(pieces):
        last = i == len(pieces) - 1
        a = dev(pkt(i | (0x80 if last else 0), p), run)
        assert a[0] == ID
        if a[1] == 0xFF:
            return ("error", a[2])
        if not last:
            assert a[1] == i, a.hex(" ")
    out = bytearray()
    n = 0
    while True:
        assert a[1] & 0x3F == n, a.hex(" ")
        out += a[2:32]
        if a[1] & 0x80:
            break
        n += 1
        a = dev(pkt(0x40 | n))
    return bytes(out[:2 + out[1]])


def echo(cmd):
    """a stand-in command handler: the reply repeats the payload backwards"""
    n = cmd[2]
    rep = bytearray(64)
    rep[0:4] = bytes([5, cmd[1] | 0x80, n, 0])
    rep[4:4 + n] = bytes(reversed(cmd[4:4 + n]))
    return bytes(rep)


def test_every_length_round_trips():
    for n in range(0, 61):
        payload = bytes((i * 7 + n) & 255 for i in range(n))
        seen = []
        got = host_send(0x21, payload, lambda c: (seen.append(c), echo(c))[1])
        assert len(seen) == 1 and seen[0][:4] == bytes([5, 0x21, n, 0]) and seen[0][4:4 + n] == payload, n
        assert seen[0][4 + n:] == bytes(60 - n), n
        assert got == bytes([0xA1, n]) + bytes(reversed(payload)), (n, got.hex(" "))


def test_no_reply_and_refused():
    assert host_send(0x38, b"\x01\x02", lambda c: None) == bytes([0, 0])
    assert host_send(0x02, b"", lambda c: "refused") == ("error", 3)


def test_pieces_out_of_order_run_nothing():
    ran = []
    a = dev(pkt(1, b"x"), lambda c: ran.append(c))
    assert a[1] == 0xFF and a[2] == 1 and not ran
    dev(pkt(0, bytes([0x22, 40]) + bytes(28)))
    a = dev(pkt(2 | 0x80, bytes(30)), lambda c: ran.append(c))   # skipped piece 1
    assert a[1] == 0xFF and a[2] == 1 and not ran


def test_length_must_match_the_pieces():
    ran = []
    a = dev(pkt(0x80, bytes([0x22, 40]) + bytes(28)), lambda c: ran.append(c))   # says 42 bytes, sent 30
    assert a[1] == 0xFF and a[2] == 2 and not ran
    dev(pkt(0, bytes([0x22, 2]) + bytes(28)))
    a = dev(pkt(1 | 0x80, bytes(30)), lambda c: ran.append(c))   # 4 bytes don't need a second piece
    assert a[1] == 0xFF and a[2] == 2 and not ran
    a = dev(pkt(0x80, bytes([0x22, 61]) + bytes(28)), lambda c: ran.append(c))
    assert a[1] == 0xFF and a[2] == 2 and not ran


def test_fetch_again_and_beyond():
    host_send(0x21, bytes(range(50)), echo)                     # 52-byte reply: 2 pieces
    a = dev(pkt(0x40)); assert a[1] == 0 and a[2:4] == bytes([0xA1, 50])
    a = dev(pkt(0x41)); assert a[1] == 0x81
    a = dev(pkt(0x42)); assert a[1] == 0xFF and a[2] == 4
    a = dev(pkt(0x43)); assert a[1] == 0xFF and a[2] == 5


def test_a_new_piece_0_restarts():
    dev(pkt(0, bytes([0x22, 40]) + bytes(28)))
    assert host_send(0x20, b"", echo) == bytes([0xA0, 0])


def vectors():
    """packet exchanges with the real C code, for checking the page's ViaDev in a browser (--vectors prints JSON)"""
    def reply(cmd_byte, payload):
        r = bytearray(64); r[0:4] = bytes([5, cmd_byte, len(payload), 0]); r[4:4 + len(payload)] = payload
        return bytes(r)
    cases = [("cmd", 0x20, b"", reply(0x20, bytes(range(1, 14)))),
             ("cmd", 0x21, bytes([0, 0, 56, 0]), reply(0x21, bytes([0, 0, 0, 56]) + bytes(range(100, 156)))),
             ("cmd", 0x22, bytes(range(59)), reply(0x22, bytes([0, 1, 2]))),
             ("cmd", 0x23, bytes(60), reply(0x23, bytes(60))),
             ("send", 0x38, bytes(range(40)), None),
             ("cmd", 0x02, b"", "refused")]
    out = []
    for kind, c, payload, r in cases:
        log = []
        msg = bytes([c, len(payload)]) + payload
        pieces = [msg[i:i + 30] for i in range(0, len(msg), 30)]
        a = None
        for i, p in enumerate(pieces):
            h = pkt(i | (0x80 if i == len(pieces) - 1 else 0), p)
            a = dev(h, lambda _c, r=r: r)
            log.append([h.hex(), a.hex()])
        n = 0
        while a[1] != 0xFF and not a[1] & 0x80:
            n += 1
            h = pkt(0x40 | n)
            a = dev(h)
            log.append([h.hex(), a.hex()])
        want = None if r in (None, "refused") or kind == "send" else r[4:4 + r[2]].hex()
        out.append({"kind": kind, "cmd": c, "payload": payload.hex(), "log": log, "result": want,
                    "error": r == "refused"})
    return out


if __name__ == "__main__":
    if "--vectors" in sys.argv:
        import json
        print(json.dumps(vectors()))
        sys.exit(0)
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    failed = 0
    for t in tests:
        try:
            t(); print("ok  ", t.__name__)
        except AssertionError as e:
            failed += 1; print("FAIL", t.__name__, e)
    print(f"{len(tests) - failed}/{len(tests)} passed")
    sys.exit(1 if failed else 0)
