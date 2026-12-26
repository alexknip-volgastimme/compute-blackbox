# SPDX-License-Identifier: GPL-3.0-only
"""USB transport from isod89/openpocket tools/uboot_rescue.py, revision
995c84b5df53aace5d83478e66e85b37d0fa4372. COMPUTE adaptation 2026-12-12:
offline loader only, strict device selection, sector permissions supplied by
the recovery planner, no key logging or general image writer.
"""
import ctypes
import ctypes.util
import hashlib
import os
import struct
import time
from dataclasses import dataclass
from pxpkg import KEY as CHIP_KEY, crc16

VID, PID = 0x4C4A, 0x8057
LOADER_URL = ("https://raw.githubusercontent.com/kagaimiq/jl-uboot-tool/"
              "c32b28e7a04f873f526ba929cb1bae9f05442fe9/data/loaderblobs/usb/wl82loader.bin")
LOADER_SHA256 = "d41da6126760c9d66660bcc0cac8d27d221806c5e369a8036921efe68dca5376"
LOADER_SIZE = 24064
LOADER_AT = 0x1C02000
FLASH_SIZE = 1 << 20
SECTOR = 0x1000
IO = 512

# the commands of the mask ROM and of the RAM loader (kagaimiq/jl-uboot-tool docs, fm1buddy), and the only ones this
# tool can send
WRITE_MEMORY, JUMP = 0xFB06, 0xFB08
READ_KEY, ONLINE_DEVICE, USB_BUFFER, READ_FLASH, RUN_APP = 0xFC09, 0xFC0A, 0xFC14, 0xFD05, 0xFC0C
ERASE_SECTOR, WRITE_FLASH = 0xFB01, 0xFB04
READ_ONLY_OPS = frozenset({WRITE_MEMORY, JUMP, READ_KEY, ONLINE_DEVICE, USB_BUFFER, READ_FLASH, RUN_APP})
WRITE_OPS = frozenset({ERASE_SECTOR, WRITE_FLASH})

# JieLi "CrcDecode" cipher of the chip key answer (key 0xFFFFFFFF); the magic is "孟黎我爱你，玉林" in GB2312
MAGIC = bytes.fromhex("c3cfc0e8ced2b0aec4e3a3acd3f1c1d6")


class RescueError(Exception):
    """Setup problem (no libusb, no access, no image): fix it and rerun."""


class GuardError(Exception):
    """A safety check refused to go on. Nothing more is sent to the pedal."""


class ScsiError(Exception):
    """A command failed; the pedal may be back after a reset."""


class DeviceGone(ScsiError):
    """The pedal left the bus (it rebooted)."""


def cipher(data):
    crc = crc16(b"\xff\xff", 0xFFFF)
    out = bytearray(data)
    for i in range(len(out)):
        crc = crc16(MAGIC[i % 16:i % 16 + 1], crc)
        out[i] ^= crc & 0xFF
    return bytes(out)

@dataclass
class Chip:
    key: int
    flash_id: int
    size: int
    io: int


def require_writer(chip):
    """Capacity permits capture only. Never infer write compatibility from it."""
    if chip.flash_id not in (0x856014, 0xEF4014, 0xC84014, 0xC22014):
        raise GuardError(f"Unsupported NOR JEDEC 0x{chip.flash_id:06X} for ROM writes")
    if chip.key != CHIP_KEY or chip.size != FLASH_SIZE:
        raise GuardError("Wrong chip profile or geometry for ROM writes")


class Uboot:
    """The mask ROM / loader protocol over a mass-storage transport: msc.execute(cdb, out, in_len, timeout_ms) -> bytes.
    Without a window nothing can be erased or written."""

    def __init__(self, msc, window=None, clock=time.monotonic):
        self.msc, self.window, self.clock = msc, window, clock

    def _command(self, op, args, out=None, in_len=0, answer=False, tries=3, timeout=2000):
        if op not in READ_ONLY_OPS and not (self.window and op in WRITE_OPS):
            raise GuardError(f"command {op:04X} is not allowed in this run")
        cdb = (op.to_bytes(2, "big") + args).ljust(16, b"\xff")
        err = None
        # A missing status can follow a completed erase or page program.
        # Only a fresh capture or a whole-sector erase can authorize replay.
        for _ in range(1 if op in WRITE_OPS else tries):
            try:
                data = self.msc.execute(cdb, out, 16 if answer else in_len, timeout)
            except DeviceGone:
                raise
            except ScsiError as e:
                err = e
                continue
            if answer and (len(data) != 16 or int.from_bytes(data[:2], "big") != op):
                err = ScsiError(f"command {op:04X}: wrong answer")
                continue
            if not answer and len(data) != in_len:
                err = ScsiError(f"command {op:04X}: {len(data)} of {in_len} bytes")
                continue
            return data[2:] if answer else data
        raise err

    def inquiry(self):
        data = self.msc.execute(b"\x12\x00\x00\x00\x24\x00", None, 36, 1000)
        text = lambda a, b: data[a:b].decode("ascii", "replace").strip()
        return text(8, 16), text(16, 32), text(32, 36)

    def mem_write(self, addr, data):
        if not (LOADER_AT <= addr and addr + len(data) <= LOADER_AT + LOADER_SIZE):
            raise GuardError(f"memory write at {addr:#x}: only the loader's RAM may be written")
        crc = crc16(data)
        self._command(WRITE_MEMORY, struct.pack(">IHB", addr, len(data), 0) + crc.to_bytes(2, "little"), out=data)

    def jump(self):
        try:  # the answer may be lost; the loader runs when READ_KEY answers
            self._command(JUMP, struct.pack(">IH", LOADER_AT, 1), answer=True, tries=1)
        except ScsiError:
            pass

    def chip_key(self):
        a = self._command(READ_KEY, struct.pack(">I", 0xAC6900), answer=True)
        k = cipher(bytes([a[5], a[4]]))
        return k[0] | k[1] << 8

    def online_device(self):
        return int.from_bytes(self._command(ONLINE_DEVICE, b"", answer=True)[2:6], "little")

    def usb_buffer(self):
        return int.from_bytes(self._command(USB_BUFFER, b"", answer=True, tries=2, timeout=1000)[:4], "big")

    keepalive = online_device

    def flash_read(self, addr, n):
        return self._command(READ_FLASH, struct.pack(">IH", addr, n), in_len=n)

    def erase_sector(self, addr):
        if self.window is None or addr % SECTOR or not self.window.holds(addr, SECTOR):
            raise GuardError(f"erase at {addr:#x} refused")
        self._command(ERASE_SECTOR, struct.pack(">I", addr), answer=True, timeout=5000)

    def flash_write(self, addr, data):
        if self.window is None or not data or (addr % SECTOR) + len(data) > SECTOR or not self.window.holds(addr, len(data)):
            raise GuardError(f"write at {addr:#x} refused")
        self._command(WRITE_FLASH, struct.pack(">IHB", addr, len(data), 0) + crc16(data).to_bytes(2, "little"), out=data)

    def run_app(self):
        try:  # it may restart before it answers
            self._command(RUN_APP, struct.pack(">I", 1), answer=True, tries=1, timeout=500)
        except ScsiError:
            pass

    def read_range(self, addr, n, io):
        out = bytearray()
        for a in range(addr, addr + n, io):
            out += self.flash_read(a, min(io, addr + n - a))
        return bytes(out)

    def write_sector(self, addr, data):
        """Erase, write in 512-byte pieces, read back and compare. NOR flash: a failed attempt is simply repeated."""
        if len(data) != SECTOR:
            raise GuardError("A full sector is required")
        for attempt in range(3):
            self.erase_sector(addr)
            for off in range(0, SECTOR, IO):
                self.flash_write(addr + off, data[off:off + IO])
            if self.read_range(addr, SECTOR, IO) == data:
                return
        raise GuardError(f"sector {addr:#x} reads back differently after 3 attempts")


def attach(dev, loader, log):
    """Steps 1 and 2: INQUIRY, loader into RAM, run it, chip key and flash id. Refuses the wrong device, key or size."""
    if len(loader) != LOADER_SIZE or hashlib.sha256(loader).hexdigest() != LOADER_SHA256:
        raise GuardError("Use the pinned wl82loader.bin (see docs/RECOVERY.md)")
    for _ in range(50):
        try:
            vendor, product, rev = dev.inquiry()
            break
        except DeviceGone:
            raise
        except ScsiError:
            time.sleep(0.2)
    else:
        raise ScsiError("the pedal does not answer INQUIRY")
    log(f"INQUIRY: {vendor} {product} {rev}")
    if vendor != "WL82" or not product.startswith("UBOOT1.00"):
        raise GuardError(f"this is not the WL82 UBOOT1.00 boot state ({vendor!r} {product!r})")
    for off in range(0, len(loader), IO):
        dev.mem_write(LOADER_AT + off, loader[off:off + IO])
    key = None
    for _ in range(3):
        dev.jump()
        try:
            key = dev.chip_key()
            break
        except DeviceGone:
            raise
        except ScsiError:
            pass
    if key is None:
        raise ScsiError("the loader did not start")
    flash_id = dev.online_device()
    size = 1 << (flash_id & 0xFF) if 0x10 <= flash_id & 0xFF <= 0x18 else 0
    log(f"loader running: flash id {flash_id:#08x} ({size // 1024} KiB)")
    if key != CHIP_KEY:
        raise GuardError("Wrong chip profile")
    if size != FLASH_SIZE:
        raise GuardError(f"flash id {flash_id:#08x} is not a 1 MiB flash: nothing was written")
    io = IO
    try:  # as big as the loader's USB buffer allows (fm1buddy: two readings of 1 MiB at 512 B took 8 s)
        top = min(dev.usb_buffer(), 0x8000) // IO * IO
    except ScsiError:
        top = IO
    while top > IO:
        try:
            if len(dev.flash_read(0, top)) == top:
                io = top
                break
        except DeviceGone:
            raise
        except ScsiError:
            pass
        top //= 2
    return Chip(key, flash_id, size, io)


# ---------------------------------------------------------------- USB: libusb through ctypes, Bulk-Only transport
def cbw(tag, cdb, data_len, data_in):
    return struct.pack("<4sIIBBB16s", b"USBC", tag, data_len, 0x80 if data_in else 0, 0, len(cdb), cdb.ljust(16, b"\0"))


def parse_csw(raw, tag):
    if len(raw) != 13:
        raise ScsiError("short status wrapper")
    sig, rtag, residue, status = struct.unpack("<4sIIB", raw)
    if sig != b"USBS" or rtag != tag:
        raise ScsiError("bad status wrapper")
    return residue, status


def mass_storage_endpoints(config):
    """(interface, bulk in, bulk out) of the Mass Storage / SCSI / Bulk-Only interface in a raw configuration descriptor."""
    iface = None
    eps = {}
    i = 0
    while i + 2 <= len(config) and config[i]:
        kind = config[i + 1]
        if i+config[i] > len(config) or config[i] < {4: 9, 5: 7}.get(kind, 2):
            raise RescueError("invalid USB configuration descriptor")
        if kind == 4:
            iface = config[i + 2] if config[i + 5:i + 8] == bytes([8, 6, 0x50]) else None
        elif kind == 5 and iface is not None and config[i + 3] & 3 == 2:
            eps["in" if config[i + 2] & 0x80 else "out"] = config[i + 2]
        i += config[i]
    if iface is None or len(eps) != 2:
        raise RescueError("no Mass Storage Bulk-Only interface found on the device")
    return iface, eps["in"], eps["out"]


class DevDesc(ctypes.Structure):
    _fields_ = [("bLength", ctypes.c_uint8), ("bDescriptorType", ctypes.c_uint8), ("bcdUSB", ctypes.c_uint16),
                ("bDeviceClass", ctypes.c_uint8), ("bDeviceSubClass", ctypes.c_uint8), ("bDeviceProtocol", ctypes.c_uint8),
                ("bMaxPacketSize0", ctypes.c_uint8), ("idVendor", ctypes.c_uint16), ("idProduct", ctypes.c_uint16),
                ("bcdDevice", ctypes.c_uint16), ("iManufacturer", ctypes.c_uint8), ("iProduct", ctypes.c_uint8),
                ("iSerialNumber", ctypes.c_uint8), ("bNumConfigurations", ctypes.c_uint8)]


E_ACCESS, E_NO_DEVICE, E_BUSY, E_TIMEOUT, E_PIPE, E_NOT_SUPPORTED = -3, -4, -6, -7, -9, -12
ACCESS_HINT = "Check libusb access and the Mass Storage driver (docs/RECOVERY.md)."


class Libusb:
    def __init__(self):
        self.lib = self._load()
        v, p, i, u8, u16 = ctypes.c_void_p, ctypes.POINTER, ctypes.c_int, ctypes.c_uint8, ctypes.c_uint16
        sig = {"libusb_init": ([p(v)], i), "libusb_exit": ([v], None), "libusb_get_device_list": ([v, p(p(v))], ctypes.c_ssize_t),
               "libusb_free_device_list": ([p(v), i], None), "libusb_get_device_descriptor": ([v, p(DevDesc)], i),
               "libusb_open": ([v, p(v)], i), "libusb_close": ([v], None), "libusb_detach_kernel_driver": ([v, i], i),
               "libusb_claim_interface": ([v, i], i), "libusb_release_interface": ([v, i], i),
               "libusb_clear_halt": ([v, u8], i), "libusb_error_name": ([i], ctypes.c_char_p),
               "libusb_control_transfer": ([v, u8, u8, u16, u16, v, u16, ctypes.c_uint], i),
               "libusb_bulk_transfer": ([v, u8, v, i, p(i), ctypes.c_uint], i)}
        for name, (args, res) in sig.items():
            f = getattr(self.lib, name)
            f.argtypes, f.restype = args, res
        self.ctx = ctypes.c_void_p()
        self.check(self.lib.libusb_init(ctypes.byref(self.ctx)), "libusb_init")

    @staticmethod
    def _load():
        for path in [os.environ.get("LIBUSB_PATH"), "/opt/homebrew/lib/libusb-1.0.dylib", "/usr/local/lib/libusb-1.0.dylib"]:
            if path and os.path.exists(path):
                return ctypes.CDLL(path)
        if ctypes.util.find_library("usb-1.0"):
            return ctypes.CDLL(ctypes.util.find_library("usb-1.0"))
        raise RescueError("libusb not found: install libusb-1.0 or set LIBUSB_PATH")

    def name(self, code):
        return self.lib.libusb_error_name(code).decode()

    def check(self, code, what):
        if code < 0:
            raise RescueError(f"{what}: {self.name(code)}")
        return code

    def open_pedal(self):
        """A claimed Bulk-Only transport to the pedal, or None when it is not on the bus (yet)."""
        devs = ctypes.POINTER(ctypes.c_void_p)()
        n = self.lib.libusb_get_device_list(self.ctx, ctypes.byref(devs))
        try:
            self.check(n, "list USB devices")
            match = None
            for i in range(n):
                desc = DevDesc()
                if self.lib.libusb_get_device_descriptor(devs[i], ctypes.byref(desc)) == 0 and (desc.idVendor, desc.idProduct) == (VID, PID):
                    if match is not None:
                        raise GuardError("Connect only one recovery device")
                    match = i
            if match is not None:
                return self._claim(devs[match])
        finally:
            self.lib.libusb_free_device_list(devs, 1)
        return None

    def _claim(self, dev):
        handle = ctypes.c_void_p()
        code = self.lib.libusb_open(dev, ctypes.byref(handle))
        if code in (E_ACCESS, E_BUSY, E_NOT_SUPPORTED):
            raise RescueError(f"cannot open the pedal ({self.name(code)}). {ACCESS_HINT}")
        if code < 0:
            return None
        buf = ctypes.create_string_buffer(512)
        got = self.lib.libusb_control_transfer(handle, 0x80, 6, 2 << 8, 0, buf, 512, 1000)
        if got < 9:
            self.lib.libusb_close(handle)
            return None
        try:
            iface, ep_in, ep_out = mass_storage_endpoints(buf.raw[:got])
        except RescueError:
            self.lib.libusb_close(handle)
            raise
        self.lib.libusb_detach_kernel_driver(handle, iface)  # macOS: root (or an entitlement); other codes are fine here
        code = self.lib.libusb_claim_interface(handle, iface)
        if code in (E_ACCESS, E_BUSY, E_NOT_SUPPORTED):
            self.lib.libusb_close(handle)
            raise RescueError(f"cannot claim the interface ({self.name(code)}). {ACCESS_HINT}")
        if code < 0:
            self.lib.libusb_close(handle)
            return None
        return LibusbMsc(self, handle, iface, ep_in, ep_out)


class LibusbMsc:
    def __init__(self, usb, handle, iface, ep_in, ep_out):
        self.usb, self.lib, self.handle, self.iface, self.ep_in, self.ep_out = usb, usb.lib, handle, iface, ep_in, ep_out
        self.tag = 0

    def close(self):
        self.lib.libusb_release_interface(self.handle, self.iface)
        self.lib.libusb_close(self.handle)

    def _bulk(self, ep, data, n, timeout):
        buf = ctypes.create_string_buffer(data, n) if data is not None else ctypes.create_string_buffer(n)
        done = ctypes.c_int()
        code = self.lib.libusb_bulk_transfer(self.handle, ep, buf, n, ctypes.byref(done), timeout)
        if code == E_NO_DEVICE:
            raise DeviceGone("the pedal left the bus")
        if code == E_PIPE:
            self.lib.libusb_clear_halt(self.handle, ep)
        if code < 0:
            raise ScsiError(f"USB transfer: {self.usb.name(code)}")
        if data is not None and done.value != n:
            raise ScsiError("short USB write")
        return buf.raw[:done.value]

    def execute(self, cdb, out, in_len, timeout=2000):
        self.tag += 1
        data_len = len(out) if out is not None else in_len
        self._bulk(self.ep_out, cbw(self.tag, cdb, data_len, out is None and in_len > 0), 31, timeout)
        data = b""
        stalled = False
        try:
            if out is not None:
                self._bulk(self.ep_out, out, len(out), timeout)
            elif in_len:
                data = self._bulk(self.ep_in, None, in_len, timeout)
        except DeviceGone:
            raise
        except ScsiError:
            stalled = True
        try:
            residue, status = parse_csw(self._bulk(self.ep_in, None, 13, timeout), self.tag)
        except DeviceGone:
            raise
        except ScsiError:
            raise ScsiError("no status after the command")
        if status or residue or stalled:
            raise ScsiError("command failed")
        return data


def wait_for_pedal(usb, log):
    """Poll until 4C4A:8057 is on the bus; claim it at once (the UBOOT window is only about 44 s)."""
    announced = False
    while True:
        msc = usb.open_pedal()
        if msc:
            return msc
        if not announced:
            log("waiting for the pedal in its UBOOT state (USB 4C4A:8057; plug it straight into this computer)")
            announced = True
        time.sleep(0.05)
