# SPDX-License-Identifier: GPL-3.0-only
"""Stage C only. Read-only measurement of LLFX with the interim LLP5 reader."""

import runpy
import struct
import sys
from binascii import crc_hqx
from pathlib import Path

sys.path.insert(0, "tools/compumulator")
import fixture


def stage_c(data):
    # This intermediate application has the LIB6 directory but still uses
    # the old snapshot pairs. Refuse any overlap. Never install this image.
    flash = bytearray([255]) * 0xFD000
    directory = bytearray(3384)
    struct.pack_into("<3I", directory, 0, 0x3642494C, 1, 0xFFFFFFFE)
    struct.pack_into("<II", directory, 3044, 0x01900601, 2)
    pages, free = fixture.pack_fixture(data, flash, directory, True)
    directory[2892 + free.pop()] = 254
    assert all(
        not directory[2892 + i] for i, p in enumerate(pages) if 0x90 <= p <= 0xA2
    )
    flash[0x90000 : 0x90000 + len(data[0x50000:0x63000])] = data[0x50000:0x63000]
    struct.pack_into("<IBBBB7s", directory, 3060, 1, 0, 7, 0, 1, b"DEFAULT")
    struct.pack_into("<I", directory, 3380, crc_hqx(directory[4:3380], 0))
    for base in (0xBF000, 0xC0000):
        flash[base : base + 3384] = directory
    return flash[0x54000:]


fixture.lib6_fixture = stage_c
runpy.run_path(
    str(Path(__file__).resolve().parents[1] / "084-dma/replay.py"), run_name="__main__"
)
