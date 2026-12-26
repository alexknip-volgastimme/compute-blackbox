# SPDX-License-Identifier: GPL-3.0-only
"""Repeat the same replay with another page location and a saturated owner map.
Usage: placement.py [cross|full|panel] firmware Q P out --order pq
"""

import runpy
import struct
import sys
from binascii import crc32, crc_hqx
from pathlib import Path

sys.path.insert(0, "tools/compumulator")
import fixture

mode = sys.argv.pop(1)
assert mode in ("full", "cross", "panel")
original = fixture.lib6_fixture


def relocate(data):
    # The five original positions are kept identical. Add a sixth copy of Q
    # and switch its position with slot 1 so the requested preset is on page 2.
    data = bytearray(data)
    at = 0x50000
    bank = data[at : at + 3572] + data[0x5B000:0x5B800]
    assert bank[8] == 31 and bank[3] == 1
    bank[8] = 63
    bank[3516:4216] = bank[716:1416]
    data[at : at + 3572] = bank[:3572]
    data[0x5B000:0x5B800] = bank[3572:]
    raw = bytearray(0x54000) + original(data)
    pages = [
        0xBF,
        0xC0,
        *range(0x54, 0x9A),
        *range(0x9B, 0xA1),
        0xA4,
        *range(0xA6, 0xBA),
        *range(0xC1, 0xDF),
        0xE5,
        *range(0xE7, 0xEE),
        *range(0xF0, 0xFD),
    ]
    d = raw[0xBF000 : 0xBF000 + 3384]
    owner = memoryview(d)[2892:3042]
    assert d[3064] == 3
    for i, sector in enumerate(pages):
        if owner[i] != 254:
            continue
        start = 4096 * sector
        if raw[start : start + 4] != b"BNK6":
            continue
        page = memoryview(raw)[start : start + 160]
        if page[8] == 0:
            assert page[32] == 1
            page[32] = 5
        else:
            assert page[24] == 5
            page[24] = 1
            if mode == "panel":
                # Q is the only saved position in a second named bank. No
                # cursor in its page may select that bank during startup.
                struct.pack_into("<IB", page, 4, 2, 0)
                page[18:20] = bytes([1, 40])
                d[3064] = 1
                struct.pack_into("<I", d, 3048, 3)
                struct.pack_into("<IBBBB4s", d, 3100, 2, 1, 4, 0, 1, b"Live")
        struct.pack_into("<I", page, 156, crc32(page[:156]))
    if mode == "full":
        # Separate every occupied extent with a synthetic owner when possible.
        # Filler records are only size-valid. No filler is loaded or executed.
        contents = raw[:]
        ids = [i for i in range(2, 150) if owner[i] not in (0, 254)]
        targets = [i for i in range(2, 150) if owner[i] != 254]
        assert len(ids) * 2 <= len(targets)
        mapping = dict(zip(ids, targets[::2]))
        old = list(owner)
        for i in targets:
            owner[i] = 0
        for i, j in mapping.items():
            a, b = pages[i] * 4096, pages[j] * 4096
            raw[b : b + 4096] = contents[a : a + 4096]
            owner[j] = old[i]
        for i in range(144):
            off = 12 + i * 20 + 18
            if d[off]:
                d[off] = mapping[d[off]]
        free = [i for i in targets if not owner[i]]
        for k in range(144):
            if not free:
                break
            if struct.unpack_from("<I", d, 12 + k * 20)[0]:
                continue
            count = min(4, len(free))
            struct.pack_into(
                "<IIIIHBB", d, 12 + 20 * k, 0x74000000 + k, 1, 1, 0, count * 3840, 0, 0
            )
            for _ in range(count):
                owner[free.pop()] = k + 1
        assert not free
    struct.pack_into("<I", d, 3380, crc_hqx(d[4:3380], 0))
    for base in (0xBF000, 0xC0000):
        raw[base : base + 3384] = d
    return raw[0x54000:]


if mode == "panel":
    import json

    import cli
    import symbols

    symbols.WATCH.extend(["bank_active"])
    main = cli.main

    def panel():
        path = Path(sys.argv[sys.argv.index("--scenario") + 1])
        spec = json.loads(path.read_bytes())
        commands = spec["events"]
        change = next(e for e in commands if "preset" in e)
        assert change == {"frame": 62210, "preset": 1}
        commands.remove(change)
        for t, key, n in [
            (1000, "home", 38000),
            (42368, "push", 2210),
            (51786, "push", 2210),
            (60000, "push", 2210),
        ]:
            commands.append(
                {"frame": t, "button": key, "action": "hold", "duration": n}
            )
        for t, n in [(40400, 1), (45978, 6), (55396, 1)]:
            commands.append({"frame": t, "encoder": n})
        commands.append(
            {
                "frame": 59000,
                "expect": {
                    "setup_group": 1,
                    "setup_cursor": 6,
                    "llp_value": 1,
                    "bank_active": 0,
                },
            }
        )
        commands.append({"frame": 84000, "expect": {"bank_active": 1}})
        commands.sort(key=lambda e: e["frame"])
        path.write_text(json.dumps(spec, indent=2))
        return main()

    cli.main = panel

fixture.lib6_fixture = relocate
runpy.run_path(
    str(Path(__file__).resolve().parents[1] / "084-dma/replay.py"), run_name="__main__"
)
