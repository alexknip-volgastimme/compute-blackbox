# SPDX-License-Identifier: GPL-3.0-only
import ctypes as c
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import recovery_win as w
import recovery_usb as u


class Scsi(unittest.TestCase):
    def test_layout(self):
        self.assertEqual(w.Direct.buffer.offset,24)
        self.assertEqual(w.Direct.cdb.offset,36 if c.sizeof(c.c_void_p)==8 else 32)
        self.assertEqual(c.sizeof(w.Direct),56 if c.sizeof(c.c_void_p)==8 else 44)

    def test_discovery(self):
        bus=w.WindowsScsi.__new__(w.WindowsScsi)
        ids=['USBSTOR\\DISK', 'USB\\VID_4C4A&PID_8057\\123']
        def id_for(node,name,*args):
            name.value=ids[node]
            return 0
        def parent(ptr,node,flags):
            ptr._obj.value=node+1
            return 0
        bus.device_id, bus.parent = id_for, parent
        self.assertTrue(bus.matches(0))
        ids[1]='USB\\VID_4C4A&PID_80570\\123'
        self.assertFalse(bus.matches(0))
        bus.paths=Mock(return_value=['a','b'])
        self.assertRaises(u.GuardError,bus.open_pedal)
        bus.paths.return_value=[]
        self.assertIsNone(bus.open_pedal())

    def test_direct(self):
        api=Mock()
        disk=w.ScsiDisk(api,1)
        def ioctl(handle,code,packet,n,output,size,returned,overlap):
            h=packet._obj.header
            self.assertEqual(code,0x4d014)
            self.assertEqual(h.buffer%4096,0)
            self.assertEqual(h.sense_offset,c.sizeof(w.Direct))
            returned._obj.value=n
            if h.direction:
                self.assertEqual(h.cdb_len,6)
                c.memmove(h.buffer,b' '*8+b'WL82    UBOOT1.00       1.00',36)
            else:
                self.assertEqual(c.string_at(h.buffer,h.count),b'abc')
            return 1
        api.control.side_effect=ioctl
        dev=u.Uboot(disk)
        self.assertEqual(dev.inquiry(),('WL82','UBOOT1.00','1.00'))
        dev.mem_write(u.LOADER_AT,b'abc')
        for op in [u.ERASE_SECTOR,u.WRITE_FLASH,0xffff]:
            self.assertRaises(u.GuardError,disk.execute,op.to_bytes(2,'big')+bytes(14),None,16)
        self.assertEqual(api.control.call_count,2)
        def short(*args):
            ioctl(*args)
            args[2]._obj.header.count-=1
            return 1
        api.control.side_effect=short
        self.assertRaises(u.ScsiError,dev.inquiry)
        api.control.side_effect=None
        api.control.return_value=0
        with patch.object(c,'get_last_error',return_value=1167,create=True),patch.object(c,'FormatError',return_value='gone',create=True):
            self.assertRaises(u.DeviceGone,dev.inquiry)
        disk.close()
        api.close.assert_called_once_with(1)


if __name__=="__main__":
    unittest.main()
