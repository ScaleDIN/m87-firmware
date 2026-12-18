"""Offline tests: no device needed.  python test_m87flash.py  (or: python -m pytest -q)

Most tests need the original firmware, which isn't in the public repository (it belongs to the keyboard's maker):
rebuild it from the maker's updater with
    python flasher/m87flash.py extract-stock "M87 Firmware Update.exe" extracted/stock_fw.bin
and copy the updater to flasher/stock/. Without them those tests are skipped."""
import os
import random
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m87flash as m  # noqa: E402

STOCK = os.path.join(os.path.dirname(__file__), "..", "extracted", "stock_fw.bin")


def vendor_reports(img: bytes, out_len: int):
    """Literal port of usb_Form.ota_write() + user_sendDataToDevice(WRITE) from the vendor tool."""
    size = len(img)
    src = bytearray(img) + b"\xFF" * 16 + b"\x00" * 64
    state, ota_index, out = 1, 0, []
    while True:
        sen = bytearray(b"\xFF" * 512)
        arr = bytearray(60)
        sen[0] = 2
        if state == 1:
            sen[1], sen[2], sen[3], sen[4] = 2, 0, 1, 0xFF
            ota_index, state = 0, 2
        else:
            sen[1] = sen[2] = 0
            for j in range(3):
                arr[20 * j] = ota_index & 0xFF
                arr[20 * j + 1] = (ota_index >> 8) & 0xFF
                a2 = bytearray(arr[20 * j:20 * j + 2])
                for k in range(16):
                    arr[20 * j + k + 2] = src[ota_index * 16 + k]
                    a2.append(src[ota_index * 16 + k])
                c = m.crc16_modbus(bytes(a2))
                arr[20 * j + 18], arr[20 * j + 19] = c & 0xFF, c >> 8
                ota_index += 1
                if ota_index * 16 >= size + 16:
                    ota_index -= 1
                    break
                sen[1] = 20 * j + 20
            sen[3:3 + sen[1]] = arr[:sen[1]]
            if sen[1] == 0:
                sen[1], sen[2], sen[3], sen[4] = 6, 0, 2, 0xFF
                n3 = (ota_index - 1) & 0xFFFF
                n4 = (65535 - n3 + 1) & 0xFFFF
                sen[5:9] = bytes([n3 & 0xFF, n3 >> 8, n4 & 0xFF, n4 >> 8])
                state = 0
        buf = bytes([5]) + bytes(sen[:out_len - 1])  # report id + sen, WriteFile(OutputReportByteLength)
        out.append(buf)
        if state == 0:
            return out


def test_crc16_known():
    assert m.crc16_modbus(b"123456789") == 0x4B37


def test_stock_image_valid():
    info = m.inspect_image(open(STOCK, "rb").read())
    assert info.problems == [] and info.crc_stored == 0xE8EEF457


def test_packets_match_vendor_tool():
    rnd = random.Random(1)
    sizes = [16, 32, 40, 47, 48, 64, 100, 1000, 4096 + 4, 143764]
    for size in sizes:
        img = bytes(rnd.randrange(256) for _ in range(size))
        for out_len in (64, 65):
            assert m.build_ota_reports(img, out_len) == vendor_reports(img, out_len), (size, out_len)


def test_appended_crc_starts_a_fresh_block_like_stock():
    # stock updater checks last_block_index*16 == size-4 (status 11 otherwise; seen on the keyboard)
    stock = open(STOCK, "rb").read()
    assert (len(stock) - 4) % 16 == 0
    for n in (0x34AC, 0x34B0, 0x34B4, 0x34BF, 0x2000):
        img = bytearray(stock[:n])
        out = m.fix_image(bytes(img), append_crc=True)
        assert (len(out) - 4) % 16 == 0 and m.inspect_image(out).problems == [], hex(n)
    bad = m.fix_image(stock[:0x34AC], append_crc=False)     # overwrite mode keeps the odd length
    assert any("multiple of 16" in p for p in m.inspect_image(bad).problems)


def test_fix_image_roundtrip():
    img = open(STOCK, "rb").read()
    assert m.fix_image(img, append_crc=False) == img
    body = bytearray(img[:-4]); body[0x100] ^= 1
    fixed = m.fix_image(bytes(body), append_crc=True)
    assert m.inspect_image(fixed).problems == []


class MockDevice:
    """Emulates the device side: validates every block and returns the OTA result."""

    def __init__(self, fail_at=None):
        self.queue, self.flash, self.started, self.fail_at, self.n = [], {}, False, fail_at, 0

    def write(self, rep):
        assert rep[0] == 5 and len(rep) == 64
        self.n += 1
        cmd, ln = rep[1], rep[2]
        if cmd == 2 and rep[4] == 1 and ln == 2:
            self.started = True
        elif cmd == 2 and rep[4] == 2 and ln == 6:
            last, neg = struct.unpack_from("<HH", rep, 6)
            ok = (last + neg) & 0xFFFF == 0 and set(self.flash) == set(range(last + 1))
            self.queue.append(bytes([5, 2, 3, 0, 6, 0xFF, 0 if ok else 9]))
            return
        else:
            assert self.started and ln % 20 == 0 and ln
            for j in range(ln // 20):
                blk = rep[4 + 20 * j:4 + 20 * j + 20]
                assert m.crc16_modbus(blk[:18]) == struct.unpack_from("<H", blk, 18)[0]
                self.flash[struct.unpack_from("<H", blk)[0]] = blk[2:18]
        if self.fail_at == self.n:
            self.queue.append(bytes([5, 2, 3, 0, 6, 0xFF, 4]))
        else:
            self.queue.append(bytes([5, 0xAA]))  # generic ack

    def read(self, timeout):
        return self.queue.pop(0) if self.queue else None


def test_mock_flash_success():
    img = open(STOCK, "rb").read()
    dev = MockDevice()
    assert m.run_ota(dev, m.build_ota_reports(img)) == 0
    data = b"".join(dev.flash[i] for i in sorted(dev.flash))
    assert data[:len(img)] == img and set(data[len(img):]) <= {0xFF}


def test_mock_flash_failure_reported():
    img = open(STOCK, "rb").read()
    assert m.run_ota(MockDevice(fail_at=100), m.build_ota_reports(img)) == 4


def test_mock_timeout():
    class Dead(MockDevice):
        def read(self, t):
            return None
    try:
        m.run_ota(Dead(), m.build_ota_reports(b"\0" * 64), timeout_s=0.01)
    except TimeoutError:
        return
    raise AssertionError("expected timeout")


# ----------------------------------------------------------------- recovery / restore safety

import builtins  # noqa: E402
import types  # noqa: E402

EXE = os.path.join(os.path.dirname(__file__), "stock", "M87 Firmware Update.exe")


class FakeKeyboard(MockDevice):
    """Mock that also answers version queries and 'reboots' into the new image after a good OTA."""

    def __init__(self, running: bytes, reject=False, dead_after=False):
        super().__init__(fail_at=None)
        self.running, self.reject, self.dead_after, self.online = running, reject, dead_after, True
        self.writes = 0

    def write(self, rep):
        self.writes += 1
        if rep[1] == 1:  # version request
            crc = struct.unpack_from("<I", self.running, len(self.running) - 4)[0]
            self.queue.append(bytes([5, 1, 8, 0]) + struct.pack("<II", 0, crc))
            return
        super().write(rep)
        if rep[1] == 2 and rep[4] == 2 and rep[2] == 6:  # end report: device answers, then reboots
            if self.reject:
                self.queue[-1] = bytes([5, 2, 3, 0, 6, 0xFF, 7])
            elif self.queue[-1][6] == 0:
                data = b"".join(self.flash[i] for i in sorted(self.flash))
                n = struct.unpack_from("<I", data, 0x18)[0]
                self.running, self.flash, self.started = data[:n], {}, False
                self.online = not self.dead_after

    def close(self):
        pass


def _args(**kw):
    a = dict(vid=m.VID, pid=m.PID, usage_page=m.USAGE_PAGE, out_len=64, force=False, yes=True,
             timeout=0.01, reboot_wait=0.01, unsafe_no_recovery=False, from_exe=None)
    a.update(kw)
    return types.SimpleNamespace(**a)


def _with_keyboard(kb, fn):
    saved = m.find_interfaces, m.open_device, m.time.sleep
    m.find_interfaces = lambda *a: [{"path": b"x"}] if kb.online else []
    m.open_device = lambda args: kb
    m.time.sleep = lambda s: None
    try:
        return fn()
    finally:
        m.find_interfaces, m.open_device, m.time.sleep = saved


def _custom_image(marker=True, descriptor=True):
    body = bytearray(open(STOCK, "rb").read()[:-4])
    body[2] = 0x01  # version field: makes it differ from the stock image
    if not descriptor:
        i = body.find(m.OTA_DESCRIPTOR_SIG); body[i:i + len(m.OTA_DESCRIPTOR_SIG)] = b"\0" * len(m.OTA_DESCRIPTOR_SIG)
    if marker:
        body[0x1000:0x1000 + len(m.OTA_SAFE_MARKER)] = m.OTA_SAFE_MARKER
    return m.fix_image(bytes(body), append_crc=True)


def test_stock_is_whitelisted_and_custom_needs_marker():
    stock = open(STOCK, "rb").read()
    assert m.recovery_problems(stock) == []
    assert len(m.recovery_problems(_custom_image(marker=False))) == 1
    assert len(m.recovery_problems(_custom_image(marker=False, descriptor=False))) == 2
    assert m.recovery_problems(_custom_image()) == []


def test_extract_stock_from_vendor_exe():
    assert m.extract_stock_from_exe(open(EXE, "rb").read()) == open(STOCK, "rb").read()


def test_load_stock_rejects_tampered_file(tmp=os.path.join(os.environ.get("TMP", "."), "tampered.bin")):
    b = bytearray(open(STOCK, "rb").read()); b[100] ^= 1
    open(tmp, "wb").write(b)
    try:
        m.load_stock(tmp)
    except ValueError:
        return
    raise AssertionError("tampered stock image accepted")


def test_restore_from_custom_back_to_stock_verifies_crc():
    kb = FakeKeyboard(running=_custom_image())
    assert _with_keyboard(kb, lambda: m.cmd_restore(_args())) == 0
    assert kb.running == open(STOCK, "rb").read()


def test_restore_using_exe_as_source():
    kb = FakeKeyboard(running=_custom_image())
    assert _with_keyboard(kb, lambda: m.cmd_restore(_args(from_exe=EXE))) == 0
    assert m.is_stock(kb.running)


def test_flash_refuses_image_without_ota_marker_before_touching_device():
    kb = FakeKeyboard(running=open(STOCK, "rb").read())
    path = os.path.join(os.environ.get("TMP", "."), "nomarker.bin")
    open(path, "wb").write(_custom_image(marker=False))
    try:
        _with_keyboard(kb, lambda: m.cmd_flash(_args(file=path)))
    except SystemExit:
        assert kb.writes == 0
        return
    raise AssertionError("image without marker was flashed")


def test_unsafe_override_requires_exact_phrase():
    kb = FakeKeyboard(running=open(STOCK, "rb").read())
    path = os.path.join(os.environ.get("TMP", "."), "nomarker.bin")
    open(path, "wb").write(_custom_image(marker=False))
    saved = builtins.input
    builtins.input = lambda prompt="": "yes"
    try:
        _with_keyboard(kb, lambda: m.cmd_flash(_args(file=path, unsafe_no_recovery=True)))
    except SystemExit:
        assert kb.writes == 0
        return
    finally:
        builtins.input = saved
    raise AssertionError("weak confirmation accepted")


def test_force_does_not_bypass_recovery_check():
    kb = FakeKeyboard(running=open(STOCK, "rb").read())
    path = os.path.join(os.environ.get("TMP", "."), "nomarker.bin")
    open(path, "wb").write(_custom_image(marker=False))
    try:
        _with_keyboard(kb, lambda: m.cmd_flash(_args(file=path, force=True)))
    except SystemExit:
        return
    raise AssertionError("--force bypassed the recovery check")


def test_flash_custom_with_marker_then_restore_roundtrip():
    path = os.path.join(os.environ.get("TMP", "."), "custom.bin")
    open(path, "wb").write(_custom_image())
    kb = FakeKeyboard(running=open(STOCK, "rb").read())
    assert _with_keyboard(kb, lambda: m.cmd_flash(_args(file=path))) == 0
    assert not m.is_stock(kb.running)
    assert _with_keyboard(kb, lambda: m.cmd_restore(_args())) == 0
    assert m.is_stock(kb.running)


def test_rejected_image_keeps_old_firmware():
    kb = FakeKeyboard(running=open(STOCK, "rb").read(), reject=True)
    path = os.path.join(os.environ.get("TMP", "."), "custom.bin")
    open(path, "wb").write(_custom_image())
    assert _with_keyboard(kb, lambda: m.cmd_flash(_args(file=path))) == 2
    assert m.is_stock(kb.running)


def test_new_firmware_silent_after_flash_is_reported():
    kb = FakeKeyboard(running=open(STOCK, "rb").read(), dead_after=True)
    path = os.path.join(os.environ.get("TMP", "."), "custom.bin")
    open(path, "wb").write(_custom_image())
    assert _with_keyboard(kb, lambda: m.cmd_flash(_args(file=path))) == 3


def test_refuses_when_keyboard_not_answering():
    kb = FakeKeyboard(running=open(STOCK, "rb").read()); kb.online = False
    try:
        _with_keyboard(kb, lambda: m.cmd_restore(_args()))
    except SystemExit:
        return
    raise AssertionError("flashed without a responding OTA interface")


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            try:
                fn(); print("ok", name)
            except FileNotFoundError as e:          # the original firmware / updater isn't here (public repository)
                print("skip", name, "(" + os.path.basename(e.filename or "") + " missing)")
