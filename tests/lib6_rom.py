# SPDX-License-Identifier: GPL-3.0-only
"""After lib6_transition.mjs. Model WL82 commands after an independent ROM attach."""
import contextlib
import io
import struct
import unittest
from pathlib import Path

from rom_recovery import CHIP, Nor, pending, r, usb


class NativeNor(Nor):
    def __init__(self, source, start):
        super().__init__(source)
        self.start = start
        self.erase_cut = self.publish_cut = None

    def execute(self, cmd, out, count, timeout):
        op, addr, length = struct.unpack_from(">HIH", cmd)
        if op == usb.ERASE_SECTOR and self.erase_cut == addr:
            self.data[addr:addr+2031] = b"\xff"*2031
            raise usb.DeviceGone("torn erase")
        if op == usb.WRITE_FLASH and addr == self.start and out[:2] != b"\xff\xff":
            assert length == len(out) == usb.IO and r.u16(cmd, 9) == r.crc(out)
            assert self.data[addr:addr+2] == b"\xff\xff"
            assert self.data[addr+2:addr+usb.IO] == out[2:]
            n = self.publish_cut if self.publish_cut is not None else usb.IO
            self.data[addr:addr+n] = out[:n]
            if self.publish_cut is not None:
                raise usb.DeviceGone("torn publication")
            return b""
        return super().execute(cmd, out, count, timeout)

    def writable(self, addr):
        return (self.start <= addr < 0x9a000 or 0x9b000 <= addr < 0xa3000
                or 0xa4000 <= addr < 0xa5000 or 0xa6000 <= addr < 0xba000
                or 0xbf000 <= addr < 0xdf000 or 0xe0000 <= addr < 0xe6000
                or 0xe7000 <= addr < 0xee000 or 0xf0000 <= addr < 0xfd000)


class Emergency(unittest.TestCase):
    def test_native(self):
        for profile, start in (("v4", 0x4000), ("modern", 0x6000)):
            for mode in ("up", "down"):
                with self.subTest(profile=profile, mode=mode):
                    self.check_image(profile, start, mode)

    def check_image(self, profile, start, mode):
        def read(name):
            return Path("build/lib6-test/" + mode + profile + name).read_bytes()

        good, saved = r.native_backup(r.archive(read("-3"), CHIP.flash_id))

        def plan(source):
            return r.native_plan(source, good, saved, saved)

        self.assertFalse(plan(good).sectors)
        bus = NativeNor(good, start)
        dirty = bytearray(good)
        for offset in range(0, r.SIZE, r.BLOCK):
            if bus.writable(offset):
                dirty[offset+111] ^= 0x55
            else:
                bad = bytearray(good)
                bad[offset+111] ^= 1
                self.assertRaises(ValueError, plan, bad)
        pending(dirty)
        self.assertRaisesRegex(ValueError, "Unknown active RAM", plan, dirty)
        dirty[0xe0000:0xe5000] = read(".torn")[0xe0000:0xe5000]
        op = plan(dirty)
        self.assertEqual(op.sectors[0], 0xe4000)
        self.assertEqual(op.sectors[-1], start)
        for offset in range(0, r.SIZE, r.BLOCK):
            self.assertEqual(op.holds(offset, r.BLOCK), bus.writable(offset))
            self.assertFalse(op.holds(offset+1, r.BLOCK))
        for sector in (0x9f, 0xa4, 0xa6, 0xb9, 0xe7, 0xe8):
            alternate = bytearray(good)
            alternate[sector*4096:sector*4096+4] = bytes.fromhex("55aaaa55")
            self.assertRaises(ValueError, plan, alternate)
        bank = bytearray(good)
        bank[0xbf001] ^= 1
        self.assertEqual(plan(bank).sectors, (0xbf000, start))
        self.assertRaises(ValueError, r.native_plan, dirty, good, 0xc22014, saved)
        self.assertRaises(ValueError, r.native_plan, dirty, good, 0x123414, 0x123414)
        for chip in r.NATIVE_CHIPS:
            self.assertEqual(r.native_plan(dirty, good, chip, chip).sectors, op.sectors)
        with contextlib.redirect_stdout(io.StringIO()):
            probes = ([("cut", a) for a in (0xe4000, 0xa4000, 0xbf000, 0x54000, start+0x800, start)]
                      + [("erase_cut", a) for a in (start, 0xe4000, 0xa4000)]
                      + [("publish_cut", n) for n in (1, 2, 31, 32, 320, 511)])
            for call, cut in probes:
                bus = NativeNor(dirty, start)
                dev = usb.Uboot(bus)
                setattr(bus, call, cut)
                with self.assertRaises(usb.DeviceGone):
                    r.apply_native(dev, CHIP, op)
                self.assertIsNone(dev.window)
                if call == "publish_cut":
                    self.assertEqual(bus.data[start+2:], good[start+2:])
                else:
                    self.assertEqual(bus.data[start:start+2], b"\xff\xff")
                setattr(bus, call, None)
                retry = plan(r.capture(dev, CHIP))
                if retry.sectors:
                    r.apply_native(dev, CHIP, retry)
                self.assertEqual(bus.data, good)
            # Also restore the starting archive after a torn migration.
            source, chip = r.native_backup(r.archive(read("-0"), saved))
            bus = NativeNor(read(".torn"), start)
            dev = usb.Uboot(bus)
            r.apply_native(dev, CHIP, r.native_plan(r.capture(dev, CHIP), source, chip, chip))
            self.assertEqual(bus.data, source)
        print("PASS", mode, profile, len(op.sectors), "writable sectors, 15 cuts, torn migration recovery")


if __name__ == "__main__":
    unittest.main()
