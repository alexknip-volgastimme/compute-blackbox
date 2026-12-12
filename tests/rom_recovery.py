# SPDX-License-Identifier: GPL-3.0-only
"""Offline WL82 command/NOR model. Optional local capture stays in memory."""
import contextlib
import io
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/recovery-kit"))
import rom_test
import device_recovery as r
from device_recovery import pxpkg, usb

CHIP = usb.Chip(pxpkg.KEY, 0x856014, r.SIZE, 32768)


def fixture(slot=0x3B740):
    payload = b"mock boot" * 100
    fields = struct.pack("<HHIIH", 1, len(payload), 0x1C02000, 16, r.crc(payload))
    header = fields + struct.pack("<H", r.crc(fields))
    boot = r.decode(header) + r.decode(payload)
    data = pxpkg.flash_image(b"OP-PRODUCT:BlackBox_972\0COMPUTE 0.2.2 m12-test-01\0",
        {"uboot.boot": boot, "cfg_tool.bin": b"tool", "cfg/eq_cfg_hw.bin": b"eq"}, m6=True, slot=slot)
    raw = bytearray(data.ljust(r.SIZE, b"\xff"))
    raw[32:64] = r.decode(pxpkg.entry(r.crc(header+payload), 160, len(boot), 0, 0, 0, "uboot.boot"))
    rf = bytearray.fromhex("55aaaa55")
    for key, length in ((106, 2), (107, 7), (108, 20), (187, 68)):
        value = bytes(range(length))
        if key == 187:
            value = value[:64] + struct.pack("<HH", r.crc(value[:64]), 0)
        rf += bytes([r.crc(value) & 255]) + (key | length << 12).to_bytes(3, "little") + value
    raw[0xBD000:0xBD000+len(rf)] = rf
    raw[0xBE000:0xBE00A] = b"test-board"
    return bytes(raw)


def pending(raw, address=0xE4F00, base=0xE0000):
    struct.pack_into("<H", raw, address+6, 0x5441)
    struct.pack_into("<I", raw, address+72, base)
    struct.pack_into("<H", raw, address, r.crc(raw[address+2:address+80]))


class Nor:
    def __init__(self, raw):
        self.data = bytearray(raw)
        self.cut = self.flip = None
        self.erased = []

    def execute(self, cmd, out, count, timeout):
        op, addr, length = struct.unpack_from(">HIH", cmd)
        if op in (usb.RUN_APP, usb.ONLINE_DEVICE):
            return cmd[:2] + bytes(14)
        if op == usb.READ_FLASH:
            assert count == length and addr+length <= r.SIZE
            if addr == self.flip:
                self.data[addr] ^= 1
            return bytes(self.data[addr:addr+count])
        assert r.HEAD <= addr < r.SIZE and not any(a <= addr < b for a,b in r.PROTECTED)
        if op == usb.ERASE_SECTOR:
            assert not addr % r.BLOCK
            self.erased.append(addr)
            self.data[addr:addr+r.BLOCK] = b"\xff"*r.BLOCK
            return cmd[:2] + bytes(14)
        assert op == usb.WRITE_FLASH and length == len(out) == 512 and r.u16(cmd, 9) == r.crc(out)
        assert self.data[addr:addr+length] == b"\xff"*length
        if self.cut == addr:
            self.data[addr:addr+31] = out[:31]
            raise usb.DeviceGone("power cut")
        self.data[addr:addr+length] = out
        return b""


def exercise(raw):
    r.verify_legacy_backup(raw, raw)
    assert r.unpack(r.archive(raw, CHIP.flash_id))[0] == raw
    damaged = bytearray(raw)
    for addr in (r.HEAD, 0x15000, 0x40000, 0x91000, 0xE0000):
        damaged[addr+21] ^= 1
    pending(damaged)
    target = r.plan(damaged, backup=raw)
    assert target.sectors[0] == 0xE4000 and target.sectors[-1] == r.HEAD
    for cut in target.sectors:
        bus = Nor(damaged)
        dev = usb.Uboot(bus)
        bus.cut = cut
        try:
            r.apply(dev, CHIP, target)
            raise AssertionError("missing disconnect")
        except usb.DeviceGone:
            assert dev.window is None
        assert not r.active_update(bus.data)
        bus.cut = None
        replay = r.plan(r.capture(dev, CHIP), backup=raw)
        r.apply(dev, CHIP, replay)
        assert bus.data == raw and not r.plan(bus.data, backup=raw).sectors


class Recovery(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = fixture()

    def test_legacy_writer_cannot_leave_unified_vm_assets(self):
        for off in (0xA4000,0xA6000,0xB9EFF):
            current = bytearray(self.raw)
            current[off] = 0
            with self.assertRaisesRegex(ValueError, "VM differs"):
                r.plan(current, backup=self.raw)
            with self.assertRaisesRegex(ValueError, "VM differs"):
                r.plan(current, official=self.raw[:0x40000])

    def test_backup(self):
        raw = self.raw
        with tempfile.TemporaryDirectory() as d:
            path = r.save_verified(Path(d), raw, CHIP.flash_id)
            r.require_migration_backup(path, raw, CHIP.flash_id)
            stale = bytearray(raw)
            stale[0x40000] ^= 1
            with self.assertRaisesRegex(ValueError, "fresh"):
                r.require_migration_backup(path, stale, CHIP.flash_id)
        self.assertEqual(r.unpack(raw, r.digest(raw).hex()), (raw, None))
        for pos in (0, 10, 12, 0xA3000, -1):
            data = bytearray(r.archive(raw, CHIP.flash_id))
            data[pos] ^= 1
            self.assertRaises(ValueError, r.unpack, data)
        for data in (raw[:-1], raw, raw+bytes(1)):
            self.assertRaises(ValueError, r.unpack, data)
        bus = Nor(raw)
        bus.flip = 0
        self.assertRaises(ValueError, r.capture, usb.Uboot(bus), CHIP)
        self.assertFalse(bus.erased)

    def test_windows_kit(self):
        raw = self.raw
        with tempfile.TemporaryDirectory() as d, patch.object(rom_test, "copies", Path(d)):
            first = r.save_verified(Path(d),raw,CHIP.flash_id)
            (Path(d)/"baseline.txt").write_text(first.name+"\n"+r.digest(raw).hex())
            self.assertRaises(ValueError, rom_test.confirmed)
            (Path(d)/"confirmed.txt").write_text(first.name)
            self.assertRaises(ValueError, rom_test.confirmed)
            second = r.save_verified(Path(d),raw,CHIP.flash_id)
            (Path(d)/"confirmed.txt").write_text(second.name)
            self.assertEqual(rom_test.confirmed(),(raw,CHIP.flash_id))
        live = bytearray(raw)
        struct.pack_into("<I",live,rom_test.PREFS,0x43540064)
        op = rom_test.test_plan(raw,live)
        bus = Nor(live)
        r.apply(usb.Uboot(bus),CHIP,op)
        self.assertEqual(bus.erased,[0x9a000])
        self.assertEqual(bus.data,raw)
        self.assertRaises(ValueError,rom_test.test_plan,raw,raw)
        for pos in (0x90001,0x9a001,0x9a005,0xfd002):
            wrong = live.copy()
            wrong[pos] ^= 1
            self.assertRaises(ValueError,rom_test.test_plan,raw,wrong)

    def test_identity_and_bounds(self):
        raw = self.raw
        self.assertEqual(r.describe(fixture(0x3A740))[1], "legacy-1")
        for addr in (0x60, 0xA0, 0x4200, 0x4000+0x120+0x3B740+4, 0xBD010, 0xBE000, 0xFF010):
            bad = bytearray(raw)
            bad[addr] ^= 1
            with self.subTest(addr=hex(addr)):
                self.assertRaises(ValueError, r.plan, raw, backup=bad)
        foreign = bytearray(raw)
        foreign[0xE8000:0xE8004] = bytes.fromhex("55aaaa55")
        self.assertRaises(ValueError, r.plan, foreign, backup=raw)
        for addr, pointer in ((0xE4F00, 0xBF000), (0xBAF00, 0xE0000)):
            busy = bytearray(raw)
            pending(busy, addr, pointer)
            self.assertRaises(ValueError, r.plan, busy, backup=raw)
            self.assertRaises(ValueError, r.plan, raw, backup=busy)
        other = bytearray(raw)
        other[0xBC000] ^= 1
        other[0xFD000] ^= 1
        self.assertEqual(r.plan(other, backup=raw).sectors, ())

    def test_disconnect_and_retry(self):
        exercise(self.raw)

    def test_cli(self):
        bus = Nor(self.raw)
        bus.close = lambda: None
        def run(*args):
            with patch.object(sys, "argv", ["device_recovery.py", *args, "--loader", str(loader),
                                           "--folder", str(folder)]):
                r.main()
        with tempfile.TemporaryDirectory() as d, patch.object(usb, "Libusb"), \
                patch.object(usb, "wait_for_pedal", return_value=bus), \
                patch.object(usb, "attach", return_value=CHIP):
            folder = Path(d) / "backup"
            loader = Path(d) / "dummy"
            loader.write_bytes(bytes(usb.LOADER_SIZE))
            with patch.object(usb, "LOADER_SHA256", r.digest(loader.read_bytes()).hex()):
                run("backup")
                original, = folder.glob("*.compute-device")
                run("preflight", str(original))
                bus.data[0x40000] ^= 1
                self.assertRaises(ValueError, run, "preflight", str(original))
                run("legacy", str(original))
                self.assertFalse(bus.erased)
                before = bytes(bus.data)
                run("restore", str(original), "--write")
                self.assertEqual(bus.erased, [0x40000])
                self.assertEqual(bus.data, self.raw)
                safety, = set(folder.glob("*.compute-device")) - {original}
                self.assertEqual(r.unpack(safety.read_bytes())[0], before)

    def test_guards(self):
        bus = Nor(self.raw)
        dev = usb.Uboot(bus)
        self.assertRaises(usb.GuardError, dev.erase_sector, r.HEAD)
        self.assertRaises(usb.GuardError, usb.attach, dev, b"wrong loader", print)
        dev.window = r.Plan(self.raw, (r.HEAD, 0, 0xBE000))
        for addr in (0, 0xBE000, 0x5000, 0x4001):
            self.assertRaises(usb.GuardError, dev.erase_sector, addr)
        self.assertRaises(usb.GuardError, dev.flash_write, 0x4FFF, b"xx")
        self.assertRaises(usb.ScsiError, usb.parse_csw, b"", 1)
        bus.flip = r.HEAD
        self.assertRaises(usb.GuardError, r.apply, dev, CHIP, r.Plan(self.raw, (r.HEAD,)))
        self.assertEqual(bus.erased, [r.HEAD]*3)
        self.assertIsNone(dev.window)
        self.assertRaises(ValueError, r.apply, dev, CHIP, r.Plan(bytes(r.SIZE), ()))

    def test_factory_synthetic_only(self):
        image = self.raw[:0x9F000]
        package = pxpkg.ufw(image, b"ota", "BlackBox_021")
        self.assertRaises(ValueError, r.factory_image, package)
        with patch.dict(r.FACTORY, {"BlackBox_021": (r.digest(package).hex(),len(image))}):
            self.assertEqual(r.factory_image(package), image)
            self.assertRaises(ValueError, r.factory_image, pxpkg.ufw(image, b"ota", "BlackBox_023"))
        parts = {name: bytes([index])*n for index,(name,(n,_)) in enumerate(r.ASSETS.items())}
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)
            with zipfile.ZipFile(path/"bank.zip","w") as z:
                for name, blob in parts.items():
                    z.writestr("nested/"+name, blob)
                    (path/name).write_bytes(blob)
            self.assertRaises(ValueError, r.factory_bank, path)
            with patch.dict(r.ASSETS, {k:(len(v),r.digest(v).hex()) for k,v in parts.items()}):
                bank = r.factory_bank(path)
                self.assertEqual(bank,r.factory_bank(path/"bank.zip"))
        damaged = bytearray(self.raw)
        damaged[r.HEAD] ^= 1
        pending(damaged)
        self.assertRaises(ValueError,r.plan,damaged,official=bytes(len(image)))
        self.assertFalse(r.active_update(r.plan(damaged, official=image).target))
        op = r.plan(damaged, official=image, bank=bank)
        r.apply(usb.Uboot(Nor(damaged)), CHIP, op)
        self.assertEqual(op.target[:len(image)],image)
        self.assertEqual(op.target[0xBF000:0xBF000+len(bank)],bank)
        self.assertEqual(op.target[0xBF000+len(bank):],self.raw[0xBF000+len(bank):])
        r.verify_legacy_backup(op.target, self.raw, image)


if __name__ == "__main__":
    with contextlib.redirect_stdout(io.StringIO()):
        if len(sys.argv) == 3 and sys.argv[1] == "--dump":
            exercise(Path(sys.argv[2]).read_bytes())
            print("PASS local capture, interrupted update and retry on in-memory NOR only", file=sys.stderr)
        else:
            unittest.main()
