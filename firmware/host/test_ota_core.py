"""Host tests for firmware/src/ota_core.c, driven by the real flasher (flasher/m87flash.py).

Build the simulator first:  firmware/host/build_sim.sh      then:  python firmware/host/test_ota_core.py
The simulator models NOR flash (program can only clear bits), the boot ROM (boots the first bank whose
flag reads "KNLT"), and records any erase/program outside the inactive bank as a violation.
"""
import ctypes
import os
import struct
import sys
import types

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "flasher"))
import m87flash as m  # noqa: E402

lib = ctypes.CDLL(os.path.join(HERE, "ota_sim.dll" if os.name == "nt" else "ota_sim.so"))
for fn, args, res in [("sim_load", [ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32], None),
                      ("sim_get", [ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32], None),
                      ("sim_handle", [ctypes.c_char_p, ctypes.c_uint32], None),
                      ("sim_pop", [ctypes.c_char_p], ctypes.c_int),
                      ("sim_boot", [], ctypes.c_int), ("sim_selftest", [], ctypes.c_int),
                      ("sim_set_running", [ctypes.c_uint32], None), ("sim_get_running", [], ctypes.c_uint32),
                      ("sim_fail_program_at", [ctypes.c_int], None), ("sim_fail_erase", [ctypes.c_int], None),
                      ("sim_ext_get", [ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32], None),
                      ("sim_ext_present", [ctypes.c_int], None), ("sim_send_fail_after", [ctypes.c_int], None)]:
    getattr(lib, fn).argtypes = args
    getattr(lib, fn).restype = res

PRODUCT = ["M87 safe shell"]       # what the simulated device reports as its USB product string
STOCK = open(os.path.join(ROOT, "flasher", "stock", "m87_stock_fw.bin"), "rb").read()
BANK = 0x40000


def flash_get(addr, n):
    buf = ctypes.create_string_buffer(n)
    lib.sim_get(addr, buf, n)
    return buf.raw


def fresh(running_image=STOCK, bank=0):
    """Keyboard with `running_image` in `bank`, other bank blank, booted."""
    lib.sim_reset()
    lib.sim_load(bank, running_image, len(running_image))
    assert lib.sim_boot() == bank


def custom_image(tag=b"A", size=None):
    """A stock-derived image that passes the flasher's recovery guard (descriptor + marker)."""
    body = bytearray(STOCK[:-4])
    body[0x1000:0x1000 + len(m.OTA_SAFE_MARKER)] = m.OTA_SAFE_MARKER
    body[0x1100] = tag[0]
    if size:
        body += bytes(size - len(body) - 4)
    return m.fix_image(bytes(body), append_crc=True)


class SimDevice:
    """m87flash Device stand-in: reports go into ota_core; a pending reboot runs the boot ROM model."""

    def write(self, rep):
        assert len(rep) == 64 and rep[0] == 5
        if lib.sim_reboot_pending():       # the keyboard reboots ~200 ms after a successful update
            lib.sim_boot()
        lib.sim_handle(rep, len(rep))

    def read(self, timeout_s):
        out = ctypes.create_string_buffer(64)
        if lib.sim_pop(out):
            return out.raw
        if lib.sim_reboot_pending():
            lib.sim_boot()                 # keyboard resets and re-enumerates
        return None

    def close(self):
        pass


def args(**kw):
    a = dict(vid=m.VID, pid=m.PID, usage_page=m.USAGE_PAGE, out_len=64, force=False, yes=True, timeout=0.01,
             reboot_wait=0.05, unsafe_no_recovery=False, from_exe=None)
    a.update(kw)
    return types.SimpleNamespace(**a)


def with_sim(fn):
    saved = m.find_interfaces, m.open_device, m.time.sleep
    m.find_interfaces = lambda *a: [{"path": b"sim", "product_string": PRODUCT[0]}]
    m.open_device = lambda a: SimDevice()
    m.time.sleep = lambda s: None
    try:
        return fn()
    finally:
        m.find_interfaces, m.open_device, m.time.sleep = saved


def run_reports(reports):
    dev = SimDevice()
    return m.run_ota(dev, reports, timeout_s=0.01)


def bank_flags():
    return flash_get(0x20, 1), flash_get(BANK + 0x20, 1)


# ------------------------------------------------------------------------------------------- tests

def test_version_reply_reports_running_image_crc():
    fresh()
    assert with_sim(lambda: m.query_version(args())) == (0, m.STOCK_CRC)


def test_selftest_passes_and_stays_in_inactive_bank():
    fresh()
    assert lib.sim_selftest() == 0
    assert lib.sim_violations() == 0
    assert flash_get(BANK + 0x3F000, 0x1000) == b"\xff" * 0x1000     # scratch left blank
    assert flash_get(0, len(STOCK)) == STOCK                          # running image untouched


def test_selftest_failure_is_flagged_in_version_reply():
    fresh()
    lib.sim_fail_erase(1)
    assert lib.sim_selftest() != 0
    ver, _ = with_sim(lambda: m.query_version(args()))
    assert ver & 0x80000000


def test_flash_custom_with_real_flasher_switches_bank():
    fresh()
    img = custom_image()
    path = os.path.join(os.environ.get("TMP", "."), "ota_custom.bin")
    open(path, "wb").write(img)
    assert with_sim(lambda: m.cmd_flash(args(file=path))) == 0      # includes the post-flash version check
    assert lib.sim_get_running() == BANK
    assert flash_get(BANK, len(img)) == img
    assert bank_flags() == (b"\x00", b"K")                          # old bank no longer bootable
    assert lib.sim_violations() == 0


def test_restore_stock_back_and_forth():
    fresh()
    for i in range(4):
        img = custom_image(tag=bytes([0x41 + i]))
        assert run_reports(m.build_ota_reports(img)) == 0
        lib.sim_boot()
        assert with_sim(lambda: m.cmd_restore(args())) == 0         # stock back, verified by CRC
        assert m.is_stock(flash_get(lib.sim_get_running(), len(STOCK)))
    assert lib.sim_violations() == 0


def test_vendor_tool_packet_stream_is_accepted():
    fresh()
    assert run_reports(m.build_ota_reports(STOCK)) == 0             # identical bytes to the vendor tool
    lib.sim_boot()
    assert lib.sim_get_running() == BANK and flash_get(BANK, len(STOCK)) == STOCK


def test_bad_image_crc_is_rejected_and_old_firmware_kept():
    fresh()
    img = bytearray(custom_image())
    img[0x2000] ^= 0xFF                                             # corrupt without fixing the CRC
    assert run_reports(m.build_ota_reports(bytes(img))) == 8         # OTA_ERR_IMAGE_CRC
    assert bank_flags() == (b"K", b"\xff")
    assert lib.sim_boot() == 0


def test_interrupted_transfer_leaves_old_firmware_bootable():
    fresh()
    reps = m.build_ota_reports(custom_image())
    dev = SimDevice()
    for r in reps[:len(reps) // 2]:
        dev.write(r)
        assert dev.read(0) is not None
    assert lib.sim_boot() == 0 and bank_flags() == (b"K", b"\xff")


def test_corrupted_block_is_rejected():
    fresh()
    reps = [bytearray(r) for r in m.build_ota_reports(custom_image())]
    reps[100][10] ^= 1                                              # payload byte; block crc now wrong
    assert run_reports([bytes(r) for r in reps]) == 1
    assert lib.sim_boot() == 0


def test_out_of_order_block_is_rejected():
    fresh()
    reps = m.build_ota_reports(custom_image())
    reps = reps[:50] + [reps[51], reps[50]] + reps[52:]
    assert run_reports(reps) == 2
    assert lib.sim_boot() == 0


def test_silent_program_failure_is_caught_by_readback():
    fresh()
    lib.sim_fail_program_at(0x5000)
    assert run_reports(m.build_ota_reports(custom_image())) == 4
    assert lib.sim_boot() == 0 and lib.sim_violations() == 0


def test_too_large_image_is_rejected_before_selftest_area():
    fresh()
    big = custom_image(size=0x3F010)
    assert run_reports(m.build_ota_reports(big)) == 3
    assert lib.sim_boot() == 0


def test_refuses_when_running_bank_has_no_valid_header():
    fresh()
    lib.sim_set_running(BANK)                                       # register says bank 1, but it's empty
    out = ctypes.create_string_buffer(64)
    lib.sim_handle(m.build_ota_reports(STOCK)[0], 64)
    assert lib.sim_pop(out) and out.raw[:7] == bytes([5, 2, 3, 0, 6, 0xFF, 11])
    assert lib.sim_violations() == 0 and flash_get(0, len(STOCK)) == STOCK


def test_data_before_start_is_rejected():
    fresh()
    assert run_reports(m.build_ota_reports(custom_image())[1:]) == 10


def test_garbage_reports_are_ignored():
    fresh()
    for rep in (b"", b"\x05", bytes(64), bytes([4]) + bytes(63), bytes([5, 2, 200, 0]) + bytes(60)):
        lib.sim_handle(rep, len(rep))
    out = ctypes.create_string_buffer(64)
    assert not lib.sim_pop(out) and lib.sim_violations() == 0


def test_flasher_stops_if_new_firmware_selftest_fails():
    fresh()
    path = os.path.join(os.environ.get("TMP", "."), "ota_custom.bin")
    open(path, "wb").write(custom_image())
    orig_write = SimDevice.write

    def write_then_break_flash(self, rep):           # flash stops erasing right after the commit
        if lib.sim_reboot_pending():
            lib.sim_fail_erase(1)
        orig_write(self, rep)
    SimDevice.write = write_then_break_flash
    try:
        assert with_sim(lambda: m.cmd_flash(args(file=path))) == 5
    finally:
        SimDevice.write = orig_write
        lib.sim_fail_erase(0)


def test_second_update_from_bank1_writes_bank0_only():
    fresh(bank=BANK)
    assert run_reports(m.build_ota_reports(custom_image())) == 0
    assert lib.sim_boot() == 0 and lib.sim_violations() == 0
    assert bank_flags() == (b"K", b"\x00")


# ------------------------------------------------------------------ read-only dump (firmware/src/dump.c)

def ext_get(addr, n):
    buf = ctypes.create_string_buffer(n)
    lib.sim_ext_get(addr, buf, n)
    return buf.raw


def test_flash_info_reports_both_chips():
    fresh()
    i = m.dump_info(SimDevice())
    assert i["int_size"] == 0x100000 and i["int_mid"] == 0x146085
    assert i["ext_jedec"] == bytes([0x5E, 0x40, 0x17]) and i["ext_rems"] == bytes([0x5E, 0x16])


def test_dump_internal_matches_flash_and_writes_nothing():
    fresh()
    before = flash_get(0, 0x100000)
    data = m.dump_range(SimDevice(), m.DUMP_READ_INT, 0, 0x50000)
    assert data == before[:0x50000]
    assert flash_get(0, 0x100000) == before and lib.sim_violations() == 0


def test_dump_external_unaligned_ranges_and_chip_end():
    fresh()
    dev = SimDevice()
    for addr, n in ((0, 1), (3, 55), (5, 57), (0x12345, 0x2001), (0x800000 - 0x30000, 0x30000)):
        assert m.dump_range(dev, m.DUMP_READ_EXT, addr, n, chunk=0x8000) == ext_get(addr, n), (hex(addr), n)


def test_dump_rejects_out_of_range():
    fresh()
    for cmd, addr, n in ((m.DUMP_READ_EXT, 0x800000 - 10, 11), (m.DUMP_READ_INT, 0x100000, 1),
                         (m.DUMP_READ_EXT, 0, 0), (m.DUMP_READ_EXT, 0, 0x100001)):
        try:
            m.dump_read(SimDevice(), cmd, addr, n)
        except IOError as e:
            assert "device error 1" in str(e)
            continue
        raise AssertionError((hex(addr), n))


def test_dump_without_external_chip_reports_error():
    fresh()
    lib.sim_ext_present(0)
    try:
        m.dump_read(SimDevice(), m.DUMP_READ_EXT, 0, 16)
    except IOError as e:
        assert "device error 3" in str(e)
        return
    raise AssertionError("no error")


def test_dump_host_stops_reading_then_next_request_works():
    fresh()
    lib.sim_send_fail_after(10)                         # firmware gives up after 10 reports
    try:
        m.dump_read(SimDevice(), m.DUMP_READ_EXT, 0, 4096, timeout_s=0.01)
    except TimeoutError:
        pass
    else:
        raise AssertionError("expected timeout")
    lib.sim_send_fail_after(-1)
    while SimDevice().read(0):
        pass
    assert m.dump_read(SimDevice(), m.DUMP_READ_EXT, 0, 4096) == ext_get(0, 4096)


def test_dump_cli_writes_file_and_refuses_stock():
    fresh()
    out = os.path.join(os.environ.get("TMP", "."), "ext_dump.bin")
    assert with_sim(lambda: m.cmd_dump_flash(args(target="external", out=out, addr=0x10000, length=0x9000))) == 0
    assert open(out, "rb").read() == ext_get(0x10000, 0x9000)
    PRODUCT[0] = "M87"                                  # the stock firmware's product string
    try:
        with_sim(lambda: m.cmd_dump_flash(args(target="external", out=out, addr=0, length=16)))
    except SystemExit as e:
        assert "refusing" in str(e)
    else:
        raise AssertionError("dump sent to stock firmware")
    finally:
        PRODUCT[0] = "M87 safe shell"


def test_dump_commands_do_not_disturb_ota():
    fresh()
    m.dump_range(SimDevice(), m.DUMP_READ_EXT, 0, 0x1000)
    assert run_reports(m.build_ota_reports(custom_image())) == 0 and lib.sim_violations() == 0


if __name__ == "__main__":
    n = 0
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print("ok", name)
            n += 1
    print(f"{n} tests passed")
