#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay the Q/P transition with 143/144 data pages occupied, one LIB5 spare."""

import hashlib
import json
import runpy
import struct
import sys
from binascii import crc32, crc_hqx
from pathlib import Path

from nor import PAGES

sys.path.insert(0, "tools/compumulator")
import cli
from fixture import unified_fixture


def full_fixture(raw, expanded, packed):
    assert expanded and packed
    data = unified_fixture(raw, expanded, packed)

    def base(page):
        return PAGES[page] * 4096 - 0x48000

    directory = data[base(0) : base(0) + 3044]
    assert directory[:4] == b"LIB5"
    ids = {struct.unpack_from("<I", directory, 12 + 20 * i)[0] for i in range(144)} - {0}
    free = [j for j in range(2, len(PAGES)) if not directory[2892 + j]]
    # Valid but deliberately fragmented tails, at most one *additional*
    # module per tail sector. This is a stress case, not a capacity estimate.
    root = Path("web/modules")
    for item in json.loads((root / "catalog.json").read_bytes())["modules"]:
        file = (root / item["file"]).read_bytes()
        assert hashlib.sha256(file).hexdigest() == item["sha256"]
        n, ident, version = struct.unpack_from("<III", file, 8)
        checksum = int.from_bytes(file[-4:], "little")
        assert len(file) == n and checksum == crc32(file[:-4])
        count = (n + 3839) // 3840
        if ident in ids or count >= len(free):
            continue
        slot = len(ids)
        assert not any(directory[12 + slot * 20 : 32 + slot * 20])
        tail = 0
        for offset in range(0, n, 3840):
            j = free.pop(0)
            start = base(j)
            chunk = file[offset : offset + 3840]
            assert chunk[:4] != bytes.fromhex("55aaaa55") or PAGES[j] not in (
                *range(0xA3, 0xBE),
                0xE7,
                0xE8,
            )
            data[start : start + len(chunk)] = chunk
            if len(chunk) < 3840:
                tail = j
            directory[2892 + j] = 255 if tail else slot + 1
        struct.pack_into("<IIIIHBB", directory, 12 + 20 * slot, ident, version, 1, checksum, n, tail, 0)
        ids.add(ident)
    assert len(free) == 1
    struct.pack_into("<I", directory, 3040, crc_hqx(directory[4:-4], 0))
    for j in range(2):
        data[base(j) : base(j) + 3044] = directory
    for j in range(len(PAGES)):
        assert data[base(j) + 3840 : base(j) + 4096] == b"\xff" * 256
    print(
        "LLFX",
        len(ids),
        "pages",
        144 - len(free),
        "spares",
        len(free),
        "nor",
        hashlib.sha256(data).hexdigest(),
        flush=True,
    )
    return data


cli.unified_fixture = full_fixture
runpy.run_path(str(Path(__file__).resolve().parent.parent / "084-dma/replay.py"), run_name="__main__")
