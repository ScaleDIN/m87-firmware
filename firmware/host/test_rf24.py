"""2.4 GHz dongle packets (src/ble/rf24.c) against the bytes captured from the stock firmware in the emulator
(re/emu24.py, docs/DONGLE_PROTOCOL.md). Build first: firmware/host/build_sim.sh"""
import ctypes
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
lib = ctypes.CDLL(os.path.join(HERE, "rf24_sim.dll" if os.name == "nt" else "rf24_sim.so"))
lib.rf24_crc16.restype = ctypes.c_uint16
lib.rf24_parse_ack.restype = ctypes.c_int
lib.rf24_tx_level.restype = ctypes.c_uint8


def build(seq, mac0, mac1, typ, data):
    out = ctypes.create_string_buffer(64)
    lib.rf24_build(out, seq, mac0, mac1, typ, len(data), bytes(data))
    return out.raw


def test_short_report_matches_stock():
    pkt = build(0, 0, 0, 0x24, bytes([0, 0, 4, 0, 0, 0, 0, 0]))
    stock = bytes.fromhex("0d 00 80 00 31 06" + " 01 00 00 00 24 08 00 00 04 00 00 00 00 00 8d 3b" * 3)
    assert pkt[:len(stock)] == stock, pkt.hex(" ")


def test_long_report_matches_stock():
    data = bytes(15); data = data[:3] + b"\x10" + data[4:]
    pkt = build(0, 0, 0, 0x27, data)
    blk = "0d 00 00 00 27 0f 00 00 00 10 00 00 00 00 00 00 00 00 00 00 00 00 f6 4e"
    stock = bytes.fromhex("0d 00 80 00 31 06 " + blk + " " + blk)
    assert pkt[:len(stock)] == stock, pkt.hex(" ")


def test_seq_and_mac_change_the_crc():
    a = build(5, 0x12, 0x34, 0x24, bytes(8))
    assert a[6:10] == bytes([1, 5, 0x12, 0x34])
    c = lib.rf24_crc16(a[6:20], 14)
    assert a[20] | a[21] << 8 == c


def test_ack_as_received_from_the_dongle():
    # captured on the keyboard 2026-12-06 (diagnostics, cmd 0x2F): TPLL payload of the dongle's ack
    p = bytes.fromhex("07 57 82 00 a0 b0 57 82 00 a0 b0 57 82 00 a0 b0")
    leds = ctypes.c_uint8(0xff)
    assert lib.rf24_parse_ack(p, len(p), ctypes.byref(leds)) == 1 and leds.value == 0


def nkro(mods, usages):
    r = bytearray(22); r[0] = mods
    for u in usages: r[1 + (u >> 3)] |= 1 << (u & 7)
    return bytes(r)


def split(rep):
    boot = ctypes.create_string_buffer(8); bm = ctypes.create_string_buffer(15)
    lib.rf24_nkro_split(rep, boot, bm)
    return boot.raw, bm.raw


def test_nkro_split_like_stock():
    boot, bm = split(nkro(0x02, [0x04, 0x2c, 0x7b]))     # Shift, A, Space, the last usage in the bitmap
    assert boot == bytes([0x02, 0, 0, 0, 0, 0, 0, 0]), boot.hex(" ")
    assert bm[0] == 0x01 and bm[(0x2c - 4) >> 3] >> ((0x2c - 4) & 7) & 1 and bm[14] == 0x80, bm.hex(" ")


def test_nkro_usages_above_the_bitmap_go_to_the_boot_report():
    boot, bm = split(nkro(0, [0x87, 0x90, 0x05]))       # International 1, Language 1, B
    assert boot[2:4] == bytes([0x87, 0x90]) and bm == bytes([0x02] + [0] * 14), (boot.hex(" "), bm.hex(" "))


def test_tunnel_packet_as_captured():
    # from the dongle 2026-12-06 after VIA "get protocol version" (0x01) on its 0xFF60 interface: TPLL payload
    raw = bytes.fromhex("2c 07 57 80 8c b0 20 01" + " 00" * 31 + " d1 00 00 00 3f ee")
    p = raw[1:]
    data = ctypes.create_string_buffer(32); n = ctypes.c_uint8()
    lib.rf24_parse_tunnel.restype = ctypes.c_int
    assert lib.rf24_parse_tunnel(p, len(p), data, ctypes.byref(n)) == 0xB0
    assert n.value == 32 and data.raw == bytes([1]) + bytes(31)
    bad = bytearray(p); bad[10] ^= 1
    assert lib.rf24_parse_tunnel(bytes(bad), len(bad), data, ctypes.byref(n)) == 0


def test_tunnel_reply_matches_stock():
    # stock's reply in the emulator (re/emu24.py, state 2, 0x92424 = 01 00 0b ...)
    out = ctypes.create_string_buffer(64)
    resp = bytes([1, 0, 0x0b]) + bytes(29)
    lib.rf24_build_reply(out, 0, 0, 0, resp, 32)
    stock = bytes.fromhex("06 0c 00 00 00 30 20 01 00 0b" + " 00" * 29 + " 5c" + " 00" * 9)
    assert out.raw[0:4] == bytes.fromhex("0d 00 80 00") and out.raw[4] == 49
    assert out.raw[5:5 + 49] == stock, out.raw[5:54].hex(" ")


def crc16(b):
    c = 0xFFFF
    for x in b:
        c ^= x
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c


def tunnel_pkt(sub, data, good_sum=True):
    """as the dongle sends it (and as re/emu_tunnel.py feeds stock)"""
    p = bytearray(44)
    p[0:4] = bytes([0x07, 0x57, 0x80, 0x8C])
    p[4], p[5] = sub, len(data)
    p[6:6 + len(data)] = data
    p[6 + len(data)] = (sub + len(data) + sum(data) + (0 if good_sum else 1)) & 0xFF
    p[42:44] = crc16(p[1:42]).to_bytes(2, "little")
    return bytes(p)


def ack_pkt():
    b = bytes([0x57, 0x82, 0]); b += crc16(b).to_bytes(2, "little")
    return bytes([0x07]) + b * 3


def tun_rx(p):
    return lib.rf24_tunnel_rx(p, len(p))


def tun_tx():
    out = ctypes.create_string_buffer(64)
    if not lib.rf24_tunnel_packet(out, 0, 0, 0):
        return None
    return out.raw[5:5 + 49]


def tun_reset():
    now = ctypes.c_uint32.in_dll(lib, "sim_now")
    now.value += 24 * 1000 * 11000                 # past the 10 s timeout
    lib.rf24_tunnel_tick()
    assert lib.rf24_tunnel_state() == 0


def test_tunnel_whole_sequence_matches_stock():
    """re/emu_tunnel.py runs stock's RX handler, VIA task and link task on the same packets; its output:
    state 2: '06 0c 00 00 00 30 20 01 00 0b ... 5c' on every send, plain acks change nothing; B2 -> state 3:
    '06 0c 00 00 00 b7 00 01 00 0b ... 5c' x3; the packet after the third -> state 0, reports go again"""
    tun_reset()
    reply = bytes.fromhex("06 0c 00 00 00 30 20 01 00 0b" + " 00" * 29 + " 5c" + " 00" * 9)
    b7 = reply[:5] + bytes([0xB7, 0]) + reply[7:]
    assert lib.rf24_tunnel_state() == 0 and tun_tx() is None
    assert tun_rx(tunnel_pkt(0xB0, bytes([1]) + bytes(31))) == 1
    assert lib.rf24_tunnel_state() == 1 and tun_tx() is None        # T_CMD: reports still go
    assert tun_rx(tunnel_pkt(0xB0, bytes([2]) + bytes(31))) == 1    # a repeat while busy: ack only
    cmd = ctypes.create_string_buffer(32)
    assert lib.rf24_tunnel_take(cmd) == 1 and cmd.raw == bytes([1]) + bytes(31)
    lib.rf24_tunnel_reply(bytes([1, 0, 0x0B]) + bytes(29))         # what our via_handle answers to 0x01 too
    assert lib.rf24_tunnel_take(cmd) == 0
    for _ in range(3):
        assert tun_tx() == reply
    assert tun_rx(ack_pkt()) == 0 and lib.rf24_tunnel_state() == 2  # plain ack: still the reply
    assert tun_rx(tunnel_pkt(0xB2, b"")) == 1 and lib.rf24_tunnel_state() == 3
    for i in range(3):
        assert tun_tx() == b7, i
        tun_rx(ack_pkt())
        assert lib.rf24_tunnel_state() == (3 if i < 2 else 0), i
    assert tun_tx() is None


def test_tunnel_b2_outside_the_reply_is_only_an_ack():
    """the 2026-12-06 incident build took a repeated B2 as a new command and answered it: must not happen"""
    tun_reset()
    assert tun_rx(tunnel_pkt(0xB2, b"")) == 1
    assert lib.rf24_tunnel_state() == 0 and tun_tx() is None
    cmd = ctypes.create_string_buffer(32)
    assert lib.rf24_tunnel_take(cmd) == 0


def test_tunnel_bad_sum_carries_nothing():
    tun_reset()
    assert tun_rx(tunnel_pkt(0xB0, bytes([1]) + bytes(31), good_sum=False)) == 1
    assert lib.rf24_tunnel_state() == 0


def test_ack_parsing():
    def blk(x, good=True):
        b = bytes([0x57, 0x82, x]); c = lib.rf24_crc16(b, 3)
        return b + bytes([c & 0xff, (c >> 8) ^ (0 if good else 1)])
    leds = ctypes.c_uint8()
    ok = bytes([7]) + blk(2) * 3
    assert lib.rf24_parse_ack(ok, len(ok), ctypes.byref(leds)) == 1 and leds.value == 2
    second = bytes([7]) + blk(1, False) + blk(1) + blk(1, False)
    assert lib.rf24_parse_ack(second, len(second), ctypes.byref(leds)) == 1 and leds.value == 1
    bad = bytes([7]) + blk(1, False) * 3
    assert lib.rf24_parse_ack(bad, len(bad), ctypes.byref(leds)) == 0
    wrong_frame = bytes([6]) + blk(1) * 3
    assert lib.rf24_parse_ack(wrong_frame, len(wrong_frame), ctypes.byref(leds)) == 0


# ---------------------------------------------------------------- pairing (Fn+R), against re/emu_pair.py
def test_search_packet_matches_stock():
    # emu_pair.py with kb_id 0x11223344, mac_word 0x02ccbbaa: stock hands its send routine this buffer
    out = ctypes.create_string_buffer(64)
    lib.rf24_build_search(out, 0x11223344, 0x02CCBBAA)
    want = bytes.fromhex("07 00 40 00 18 02 57 10 02 44 33 22 11 aa bb cc 02" + " 00" * 12)
    assert out.raw[:len(want)] == want, out.raw[:30].hex(" ")


def pair_reply(new_id, mac_word, flag=0):
    """as emu_pair.py builds it from what stock's RX handler (RAM 0x1B78) checks; returns the TPLL payload"""
    r = bytearray(0x30)
    r[5], r[6], r[8] = 0x03, 0x57, 0x80
    r[0x0E] = flag
    r[0x11:0x15] = new_id.to_bytes(4, "little")
    r[0x15:0x19] = mac_word.to_bytes(4, "little")
    return bytes(r[5:5 + 0x18])


def test_pair_reply_accept_and_reject():
    lib.rf24_parse_pair_reply.restype = ctypes.c_int
    i, ns = ctypes.c_uint32(), ctypes.c_int()
    p = pair_reply(0xA1B2C3D4, 0x02CCBBAA)
    assert lib.rf24_parse_pair_reply(p, len(p), 0x02CCBBAA, ctypes.byref(i), ctypes.byref(ns)) == 1
    assert i.value == 0xA1B2C3D4 and ns.value == 0
    p = pair_reply(0xA1B2C3D4, 0x02CCBBAB)                     # for another keyboard (stock: ignored)
    assert lib.rf24_parse_pair_reply(p, len(p), 0x02CCBBAA, ctypes.byref(i), ctypes.byref(ns)) == 0
    p = pair_reply(0xA1B2C3D4, 0x02CCBBAA, 0xAA)               # stock doesn't store this one
    assert lib.rf24_parse_pair_reply(p, len(p), 0x02CCBBAA, ctypes.byref(i), ctypes.byref(ns)) == 1 and ns.value == 1
    bad = bytearray(pair_reply(0xA1B2C3D4, 0x02CCBBAA)); bad[0] = 0x07
    assert lib.rf24_parse_pair_reply(bytes(bad), len(bad), 0x02CCBBAA, ctypes.byref(i), ctypes.byref(ns)) == 0


READ = ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8), ctypes.c_uint32)
ERASE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint32)
PROG = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8), ctypes.c_uint32)
SEND = ctypes.CFUNCTYPE(None, ctypes.POINTER(ctypes.c_uint8))


class Hal(ctypes.Structure):
    _fields_ = [("read", READ), ("erase_sector", ERASE), ("program", PROG), ("send_report", SEND)]


class Flash:
    """one 4 KB sector at 0xE4000; erase and program refused anywhere else (as hal_b91.c pair_allowed)"""
    def __init__(self):
        self.mem = bytearray(b"\xff" * 0x1000); self.erases = 0; self.bad = []
        def rd(a, b, n):
            for k in range(n): b[k] = self.mem[a - 0xE4000 + k]
        def er(a):
            if a != 0xE4000: self.bad.append(("erase", a)); return -1
            self.mem[:] = b"\xff" * 0x1000; self.erases += 1; return 0
        def pg(a, b, n):
            if not (0xE4000 <= a and a + n <= 0xE5000) or (a & 0xFF) + n > 0x100: self.bad.append(("prog", a)); return -1
            for k in range(n): self.mem[a - 0xE4000 + k] &= b[k]
            return 0
        self.hal = Hal(READ(rd), ERASE(er), PROG(pg), SEND(lambda r: None))


def test_pair_record_store_and_load():
    f = Flash(); i = ctypes.c_uint32()
    assert lib.rf24_prec_load(ctypes.byref(f.hal), ctypes.byref(i)) == 0
    for n in range(300):                                    # past two sector fills: wear levelling + erase
        assert lib.rf24_prec_store(ctypes.byref(f.hal), 0x10000 + n, 0x02CCBBAA, 0x11223344) == 0, n
        assert lib.rf24_prec_load(ctypes.byref(f.hal), ctypes.byref(i)) == 1 and i.value == 0x10000 + n, n
    assert f.erases == 2 and not f.bad, (f.erases, f.bad)
    r = bytes(f.mem[0:32])
    assert r[:4] == b"RF\x01\x00" and r[4:8] == (0x10000 + 256).to_bytes(4, "little"), r.hex(" ")
    f.mem[4 + 32 * 43] ^= 1                                 # the newest record damaged: the one before counts
    assert lib.rf24_prec_load(ctypes.byref(f.hal), ctypes.byref(i)) == 1 and i.value == 0x10000 + 298


# ---------------------------------------------------------------- B3 / B4 from the dongle, against re/emu_tunnel.py runs
def raw_tunnel(sub, body):
    """[07 57 80 8C][sub][body][0 ...][crc16 at 42], the body as the dongle sends it (no automatic sum)"""
    p = bytearray(44)
    p[0:4] = bytes([0x07, 0x57, 0x80, 0x8C]); p[4] = sub; p[5:5 + len(body)] = body
    p[42:44] = crc16(p[1:42]).to_bytes(2, "little")
    return bytes(p)


def test_b3_pc_asleep_as_stock():
    # stock (emulated): [01 01 02] sets the sleep counter, [01 00 01] and [01 01 03] don't; len isn't fixed
    for body, want in [(b"\x01\x01\x02", 1), (b"\x01\x00\x01", 0), (b"\x01\x01\x03", 0), (b"\x02\x01\x03", 1)]:
        assert tun_rx(raw_tunnel(0xB3, body)) == 1
        assert lib.rf24_host_asleep() == want, body.hex(" ")
        assert lib.rf24_host_asleep() == 0                  # once per B3


def test_b4_echoed_once_as_b5_like_stock():
    out = ctypes.create_string_buffer(64)
    assert lib.rf24_b5_packet(out, 0, 0, 0) == 0
    tun_rx(raw_tunnel(0xB4, b"\x04\x11\x22\x33\x67"))       # bad sum: nothing
    assert lib.rf24_b5_packet(out, 0, 0, 0) == 0
    tun_rx(raw_tunnel(0xB4, b"\x04\x11\x22\x33\x66"))
    assert lib.rf24_b5_packet(out, 0, 0, 0) == 1
    stock = bytes.fromhex("06 0c 00 00 00 b5 04 11 22 33 66" + " 00" * 38)   # emulated link task, after a B4
    assert out.raw[5:5 + 49] == stock, out.raw[5:54].hex(" ")
    assert lib.rf24_b5_packet(out, 0, 0, 0) == 0            # one shot
    tun_rx(raw_tunnel(0xB6, b"\x04\x44\x55\x66\xff"))       # B6: stored by stock, nothing sent
    assert lib.rf24_b5_packet(out, 0, 0, 0) == 0


def test_tx_power_levels_as_stock():
    # MAC-sector bytes 9 / 10 (0x20009F58): blank -> 0x12 (+5.7 dBm, link) / 0x86 (-8.8 dBm, search)
    assert lib.rf24_tx_level(0xFF, 0) == 0x12 and lib.rf24_tx_level(0xFF, 1) == 0x86
    assert lib.rf24_tx_level(0x94, 0) == 0x94 and lib.rf24_tx_level(0x3F, 1) == 0x3F


def test_keepalive_matches_stock():
    # re/emu_tunnel.py state with stock's 1 ms counter 0x80E65 = 10: the link task sends type 0, len 1, data 00
    pkt = build(0, 0, 0, 0x00, bytes([0]))
    stock = bytes.fromhex("0d 00 80 00 31 06" + " 01 00 00 00 00 01 00 00 00 00 00 00 00 00 a6 50" * 3)
    assert pkt[:len(stock)] == stock, pkt.hex(" ")


def test_keepalive_every_10_ms_when_idle():
    ms = 24 * 1000                                  # system timer ticks per ms (stub: 24 MHz)
    due = lib.rf24_keepalive_due
    assert due(0, 0, 0, 10 * ms) == 1 and due(0, 0, 0, 10 * ms - 1) == 0
    assert due(1, 0, 0, 50 * ms) == 0               # a report is queued / in flight: it goes instead
    assert due(0, 1, 0, 50 * ms) == 0               # the tunnel reply / B7 go out in every slot
    assert due(0, 0, 0xFFFFFFFF - 5 * ms, 5 * ms) == 1   # timer wrap


def test_exchange_log_armed_by_a_new_command():
    tun_reset()
    out = ctypes.create_string_buffer(60)
    assert tun_rx(tunnel_pkt(0xB0, bytes([1]) + bytes(31))) == 1
    lib.rf24_diag_log(out, 0)
    assert out.raw[0] == 0 and out.raw[2:] == bytes(58)          # armed, empty: exchanges come from the radio only
    tun_reset()


def test_zz_power_follows_search():          # runs last: rf24_init changes the link state for the other tests
    pw = ctypes.c_int.in_dll(lib, "sim_power")
    lib.rf24_init(None)                     # stub flash is blank, as this keyboard's MAC sector bytes 9-11
    assert pw.value == 0x12
    lib.rf24_pair_start()
    assert pw.value == 0x86, hex(pw.value)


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
