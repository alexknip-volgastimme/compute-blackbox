# SPDX-License-Identifier: GPL-3.0-only
"""Windows disk class interface, with stock USBSTOR. No volume mount or driver changes.
Protocol reference: kagaimiq/jl-uboot-tool c32b28e, scsiio/win32port.py and jldevfind.py.
"""
import ctypes as c
import re
from uuid import UUID

from recovery_usb import READ_ONLY_OPS, WRITE_MEMORY, VID, PID, DeviceGone, GuardError, RescueError, ScsiError

U8, U16, U32, PTR = c.c_uint8, c.c_uint16, c.c_uint32, c.c_void_p
GUID = U8 * 16
DISK = GUID.from_buffer_copy(UUID('53f56307-b6bf-11d0-94f2-00a0c91efb8b').bytes_le)
INVALID = PTR(-1).value
DIRECT = 0x4D014  # IOCTL_SCSI_PASS_THROUGH_DIRECT
USB_ID = re.compile(rf"USB\\VID_{VID:04X}&PID_{PID:04X}(?:&[^\\]*)?\\", re.I)


class Interface(c.Structure):
    # SP_DEVICE_INTERFACE_DATA and SP_DEVINFO_DATA have identical layouts.
    _fields_ = [('size', U32), ('guid', GUID), ('flags_or_devinst', U32), ('reserved', PTR)]


class Direct(c.Structure):
    _fields_ = [('length', U16), ('status', U8), ('path', U8), ('target', U8),
                ('lun', U8), ('cdb_len', U8), ('sense_len', U8), ('direction', U8),
                ('count', U32), ('seconds', U32), ('buffer', PTR), ('sense_offset', U32),
                ('cdb', U8*16)]


class Packet(c.Structure):
    _fields_ = [('header', Direct), ('sense', U8*32)]


def api(dll, name, ret, *args):
    fn = getattr(dll, name)
    fn.restype, fn.argtypes = ret, args
    return fn


class WindowsScsi:
    def __init__(self):
        setup, cfg, kernel = (c.WinDLL(n, use_last_error=True)
                              for n in ('setupapi', 'cfgmgr32', 'kernel32'))
        self.devices = api(setup, 'SetupDiGetClassDevsW', PTR, PTR, PTR, PTR, U32)
        self.enum = api(setup, 'SetupDiEnumDeviceInterfaces', U32, PTR, PTR, PTR, U32, PTR)
        self.detail = api(setup, 'SetupDiGetDeviceInterfaceDetailW', U32, PTR, PTR, PTR, U32, PTR, PTR)
        self.release = api(setup, 'SetupDiDestroyDeviceInfoList', U32, PTR)
        self.device_id = api(cfg, 'CM_Get_Device_IDW', U32, U32, PTR, U32, U32)
        self.parent = api(cfg, 'CM_Get_Parent', U32, PTR, U32, U32)
        self.open = api(kernel, 'CreateFileW', PTR, c.c_wchar_p, U32, U32, PTR, U32, U32, PTR)
        self.close = api(kernel, 'CloseHandle', U32, PTR)
        self.control = api(kernel, 'DeviceIoControl', U32, PTR, U32, PTR, U32, PTR, U32, PTR, PTR)

    def matches(self, node):
        name, parent = c.create_unicode_buffer(512), U32()
        for _ in range(12):
            if self.device_id(node, name, len(name), 0):
                return False
            if name.value.upper().startswith("USB\\"):
                return bool(USB_ID.match(name.value))
            if self.parent(c.byref(parent), node, 0):
                return False
            node = parent.value
        return False

    def paths(self):
        handle = self.devices(c.byref(DISK), None, None, 0x12)  # PRESENT | DEVICEINTERFACE
        if handle == INVALID:
            raise c.WinError(c.get_last_error())
        try:
            paths = []
            item, info = Interface(c.sizeof(Interface)), Interface(c.sizeof(Interface))
            index = 0
            while self.enum(handle, None, c.byref(DISK), index, c.byref(item)):
                index += 1
                needed = U32()
                self.detail(handle, c.byref(item), None, 0, c.byref(needed), None)
                if not 6 <= needed.value <= 65536:
                    raise RescueError("Disk enumeration changed. Reconnect and retry.")
                data = c.create_string_buffer(needed.value)
                U32.from_buffer(data).value = 8 if c.sizeof(PTR)==8 else 6
                if not self.detail(handle, c.byref(item), data, needed.value, None, c.byref(info)):
                    raise c.WinError(c.get_last_error())
                if self.matches(info.flags_or_devinst):
                    # cbSize includes padding on Win64. DevicePath itself starts at byte 4.
                    paths.append(c.wstring_at(c.addressof(data)+4))
            if c.get_last_error() != 259:  # ERROR_NO_MORE_ITEMS
                raise c.WinError(c.get_last_error())
            return paths
        finally:
            self.release(handle)

    def open_pedal(self):
        paths = self.paths()
        if not paths:
            return None
        if len(paths) != 1:
            raise GuardError("Multiple 4C4A:8057 disks. Connect only one pedal.")
        # Both access flags required by the IOCTL, even for INQUIRY. Share with Windows.
        h = self.open(paths[0], 0xc0000000, 3, None, 3, 0, None)
        if h == INVALID:
            code = c.get_last_error()
            if code == 5:
                raise RescueError("Access denied (5). Run as administrator. Keep the stock driver.")
            raise c.WinError(code)
        return ScsiDisk(self, h)


class ScsiDisk:
    def __init__(self, api, handle):
        self.api, self.handle = api, handle

    def close(self):
        if self.handle is not None:
            self.api.close(self.handle)
            self.handle = None

    def execute(self, cdb, out, in_len, timeout=2000):
        # The native transport is qualified for NOR reads only, even with a write window.
        op = int.from_bytes(cdb[:2], "big")
        inquiry = cdb == bytes.fromhex("12 00 00 00 24 00") and in_len == 36
        if not (inquiry or (len(cdb)==16 and op in READ_ONLY_OPS)) or (out is not None) != (op==WRITE_MEMORY):
            raise GuardError("This transport allows only the ROM read protocol")
        n = len(out) if out is not None else in_len
        if not self.handle or not 1 <= len(cdb) <= 16 or not 0 < n <= 32768 or (out is not None and in_len):
            raise GuardError("Invalid SCSI request")
        packet, done = Packet(), U32()
        h = packet.header
        h.length, h.cdb_len, h.cdb[:len(cdb)] = c.sizeof(Direct), len(cdb), cdb
        h.sense_len, h.sense_offset = len(packet.sense), Packet.sense.offset
        h.seconds = max(1, (timeout+999)//1000)
        h.direction, h.count = int(out is None), n
        # Page-aligned and kept alive through the synchronous call.
        buf = c.create_string_buffer(n+4095)
        ptr = (c.addressof(buf)+4095) & ~4095
        h.buffer = ptr
        if out is not None:
            c.memmove(ptr, out, n)
        p, size = c.byref(packet), c.sizeof(packet)
        if not self.api.control(self.handle, DIRECT, p, size, p, size, c.byref(done), None):
            code = c.get_last_error()
            error = DeviceGone if code in (6, 55, 433, 1167) else ScsiError
            raise error(f"SCSI {cdb[:2].hex()} WinError {code}: {c.FormatError(code)}")
        if done.value < c.sizeof(Direct) or h.status or h.count != n:
            sense = packet.sense
            raise ScsiError(f"SCSI {cdb[:2].hex()} status={h.status} bytes={h.count}/{n} "
                            f"sense={sense[2]&15:02x}/{sense[12]:02x}/{sense[13]:02x}")
        return c.string_at(ptr,n) if out is None else b""
