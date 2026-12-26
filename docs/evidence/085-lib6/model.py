#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay actual LIB5 allocations and compare host-only LIB6/PRESET BANK designs."""

import argparse
import csv
import hashlib
import json
import struct
import subprocess
from binascii import crc32, crc_hqx
from pathlib import Path

from banks import EMPTY, PAYLOAD, Full, bank_pages, exercise, journal_churn, writes
from nor import PAGES, RESTRICTED, rows

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
WEB = ROOT / "web"
UNIT = 4096
BANK_CODE = 6144
STORE_CODE = 4096


def read(part):
    file = WEB / part
    result = []
    for info in json.loads(file.read_bytes())["modules"]:
        data = (file.parent / info["file"]).read_bytes()
        assert len(data) == int.from_bytes(data[8:12], "little")
        assert hashlib.sha256(data).hexdigest() == info["sha256"]
        result.append((info["name"], data))
    return result


def csvout(name, fields, records):
    with (HERE / (name + ".csv")).open("w", newline="") as fp:
        w = csv.writer(fp, lineterminator="\n")
        w.writerow(fields.split())
        w.writerows(records)


def pages(extra):
    return [s for s in PAGES[2:] if not 0x48 <= s < 0x48 + extra // 4] + [
        *range(0x90, 0x9A),
        *range(0x9B, 0xA1),
    ]


class Library:
    """Insertion order as in store_change_kind, store_allocate and store_pack_tail.
    Each full page gets an owner. Move the fullest compatible tail to a free
    sector before freeing its old page. Keep one reserve for mutable transactions.
    """

    def __init__(self, extents, occupied=0, slots=144, mutable=False):
        self.extents = extents
        self.slots = slots
        self.spare = extents[-1] if mutable or occupied else None
        self.used = {i: 0 for i in extents[:occupied]}
        self.n = self.volume = self.pad = self.moves = 0

    @property
    def free(self):
        return len(self.extents) - len(self.used) - 1

    @property
    def lost(self):
        return sum(PAYLOAD - v for v in self.used.values() if v)

    def insert(self, data):
        if self.n >= self.slots or not 68 <= len(data) <= 65534:
            raise Full
        used = self.used.copy()
        order = self.extents

        def alloc(buf, lo=0):
            for i, s in enumerate(order):
                if i < lo or s in used or s == self.spare:
                    continue
                if buf[:4] == b"\x55\xaa\xaa\x55" and (0xA3 <= s < 0xBE or s in (0xE7, 0xE8)):
                    continue
                used[s] = 0
                return i
            raise Full

        whole, tail = divmod(len(data), PAYLOAD)
        start = 0
        for j in range(whole):
            start = 1 + alloc(data[j * PAYLOAD :][:PAYLOAD], start)
        aligned = (tail + 15) & ~15
        src = None
        if tail:
            options = [s for s in order if used.get(s) and used[s] + aligned <= PAYLOAD]
            src = max(options, key=used.get) if options else None
            dst = order[alloc(data[whole * PAYLOAD :])]
            used[dst] = aligned + (used.pop(src) if src else 0)
        if len(used) >= len(order):
            raise Full
        self.used = used
        self.n += 1
        self.volume += len(data)
        self.pad += aligned - tail
        self.moves += int(bool(src))

    def fill(self, entries):
        for name, data in entries:
            self.insert(data)
        return self


def named_resources():
    import base64

    js = """import {packNamBank} from './web/nam.js';
import {readFileSync as read} from 'node:fs';
const template=read('web/modules/pedal-effects-v1/NAM-DUAL.llfx');
for(const count of [1,3,7]) {
  const data=packNamBank(template,Array.from({length:count},(_,i)=>({name:'Test '+i,weights:new Array(1871).fill(0)})));
  console.log(Buffer.from(data).toString('base64'));
}"""
    banks = subprocess.check_output(["node", "--input-type=module", "-e", js], cwd=ROOT).splitlines()
    out = [("NAM" + str(n), base64.b64decode(b)) for n, b in zip((1, 3, 7), banks)]
    folder = WEB / "modules/pedal-effects-v1/ir"
    out += [(p.stem, p.read_bytes()) for p in (folder / "Atlanta.llir", folder / "1960A.llir")]
    # Size fixture only. 48 maximum MPU2 records, no synthetic DSP or published files.
    out.append(("MPU2x48", b"MPU2" + bytes(8 + 48 * 64)))
    return out


def corpus(q, p):
    samples = [bytes(444), bytes(700), bytes(736)]
    for i, path in enumerate((q, p)):
        if not path:
            continue
        data = path.read_bytes()
        assert data[:4] in (b"LLP2", b"LLP4") and len(data) == len(samples[i]) + 12
        assert int.from_bytes(data[4:8], "little") == len(data)
        assert int.from_bytes(data[-4:], "little") == crc_hqx(data[4:-4], 0)
        samples[i] = data[8:-4]
    return samples


def catalog_test():
    # A/B descriptor models. CRC covers payload and monotone serial, with
    # the commit header in the last programmed (first physical) page.
    def make(seq):
        b = bytearray(EMPTY)
        b[4:3400] = bytes([seq]) * 3396
        struct.pack_into("<I", b, 0, crc32(b[4:PAYLOAD]))
        return bytes(b)

    def seq(data):
        if crc32(data[4:PAYLOAD]) != int.from_bytes(data[:4], "little"):
            return 0
        return data[4]

    count = 0
    for partial in writes(make(1), make(3)):
        winner = max(seq(make(2)), seq(partial))
        assert winner == 2 or (winner == 3 and partial == make(3))
        count += 1
    assert winner == 3
    return count


def run(q=None, p=None):
    basic = read("basic/manifest.json")
    modules = read("modules/catalog.json")
    assert len(basic) == 48 and len(modules) >= 134
    small = sorted(modules, key=lambda x: len(x[1]))
    other = named_resources()
    samples = corpus(q, p)
    tests = exercise(samples)
    tests["catalog_cuts"] = catalog_test()
    tests["journal_gc_1000"] = {n: journal_churn(n) for n in (444, 700, 736)}
    tests["basic_sha256"] = hashlib.sha256((WEB / "basic/manifest.json").read_bytes()).hexdigest()
    tests["resources"] = {n: len(d) for n, d in other}
    tests["catalog_sha256"] = hashlib.sha256((WEB / "modules/catalog.json").read_bytes()).hexdigest()
    tests["catalog_entries"] = len(modules)
    tests["basic_file_bytes"] = sum(len(d) for _, d in basic)
    tests["basic_pages"] = len(Library(PAGES[2:]).fill(basic).used)
    tests["sector_mask"] = []
    for modern in (False, True):
        table = list(rows(modern))
        assert len(table) == 256 and all(table[i][9] == "нет" for i in RESTRICTED)
        assert [i for i, r in enumerate(table) if r[9] == "пул"] == sorted(PAGES)
    # 80..BF prefixes and all high mask words from m6_layout.h.
    for i in range(256):
        mask = (0x83FFFFD0, 0x7FFFFFFF, 0x1FFF3FBF)
        high = i >= 0xA4 and (mask[(i - 0xA0) // 32] >> (i % 32)) & 1
        if high:
            tests["sector_mask"].append(f"{i:02X}")
        assert bool(high) == (i >= 0xA4 and (i in PAGES or 0xE0 <= i <= 0xE4))
    # A packed tail cannot borrow the bank's spare, even for one call.
    tiny = Library([1, 3, 7], 1)
    tiny.insert(bytes(68))
    try:
        tiny.insert(bytes(68))
    except Full:
        pass
    else:
        raise AssertionError("borrowed mutable spare for tail copy")
    assert tiny.free == 0 and set(tiny.used) == {1, 3}
    # Regression check for the boot record at -256 in a synthetic image.
    image = bytearray(b"\xff" * (1 << 20))
    offset = 0xDFF00
    image[offset + 6 : offset + 8] = b"AT"
    struct.pack_into("<H", image, offset, crc_hqx(image[offset + 2 : offset + 80], 0))
    assert list(rows(False, image))[0xDF][-2:] == [1, True]
    image[offset + 79] ^= 1
    assert list(rows(True, image))[0xDF][-2:] == [1, False]
    patterns = []
    for name, lengths in [("Q", [444]), ("P", [700]), ("LLP5", [736]), ("Q+P", [444, 700])]:
        for count in (0, 1, 5, 10, 20, 40, "sparse"):
            pos = list(range(0, 40, 5)) if count == "sparse" else list(range(count))
            data = [(slot, lengths[i % len(lengths)]) for i, slot in enumerate(pos)]
            a, b, c, d = [bank_pages(s, data) for s in "ABCD"]
            for n in (1, 2, 4, 8):
                patterns.append([name, count, n, a * n, b * n, c * n, d * n, 1, 2])
    csvout("banks", "body occupied banks A B C D shared_spare catalogs", patterns)
    memory = json.loads((HERE / "memory.json").read_text())
    layouts = []
    mixtures = []
    for code, extra in [("LIB5-A", 0), ("LIB5-D", 0)] + [("LIB6", e) for e in (0, 16, 32, 40, 44, 48, 64)]:
        future = code == "LIB6"
        ext = pages(extra) if future else PAGES[2:]
        assert len(ext) == len(set(ext)) == (160 - extra // 4 if future else 144)
        assert not RESTRICTED.intersection(ext)
        # 144 immutable entries, up to 8 additional 40-byte bank descriptors.
        cost = STORE_CODE + BANK_CODE if future else 0
        free = [
            memory[("A" if code == "LIB5-A" else "D") + "-" + prof]["free"] + extra * 1024 - cost
            for prof in ("Legacy", "Modern")
        ]
        header = (12 + 144 * 20 + len(ext) + 2 + 3) // 4 * 4 + 4 + (8 * 40 + 16 if future else 0)
        assert header <= PAYLOAD
        for sectors in [0, 2, 4, 8, 16, 32, 64] if future else [0]:
            catalog = Library(ext, sectors, mutable=future)
            for _, data in basic:
                try:
                    catalog.insert(data)
                except Full:
                    break
            layouts.append(
                [
                    code,
                    extra,
                    *free,
                    len(ext),
                    header,
                    len(ext) * PAYLOAD,
                    sectors,
                    (len(ext) - sectors - 1) * PAYLOAD,
                    len(catalog.used) - sectors,
                    catalog.free * PAYLOAD if catalog.n == len(basic) else "FULL",
                    catalog.lost,
                    catalog.pad,
                    144 - catalog.n,
                    catalog.n,
                ]
            )
        reserve = 8 if future else 0
        pools = [
            ("Basic", basic),
            ("small20", small[:20]),
            ("large10", small[-10:]),
            ("small_then_large", small[:20] + small[-10:]),
            ("all_by_size", small),
            ("large_first", small[::-1]),
        ]
        for name, entries in pools:
            lib = Library(ext, reserve, mutable=future)
            for _, data in entries:
                try:
                    lib.insert(data)
                except Full:
                    break
            mixtures.append(
                [
                    code,
                    extra,
                    name,
                    lib.n,
                    lib.volume,
                    len(lib.used) - reserve,
                    lib.free,
                    lib.lost,
                    lib.pad,
                    lib.moves,
                    144 - lib.n,
                ]
            )
        for name, data in other + [("mixed", None)]:
            lib = Library(ext, reserve, mutable=future).fill(basic)
            for _, blob in [(name, data)] * 144 if data else [other[i] for i in (0, 1, 2, 3, 4, 5)]:
                try:
                    lib.insert(blob)
                except Full:
                    break
            mixtures.append(
                [
                    code,
                    extra,
                    "Basic+" + name,
                    lib.n,
                    lib.volume,
                    len(lib.used) - reserve,
                    lib.free,
                    lib.lost,
                    lib.pad,
                    lib.moves,
                    144 - lib.n,
                ]
            )
    csvout(
        "layouts",
        "layout extra_KiB legacy_B modern_B pages directory_B gross_B bank_pages net_B basic_pages after_basic_B holes_B pad_B slots_left installed_basic",
        layouts,
    )
    csvout(
        "packing",
        "layout extra_KiB scenario files file_B pages free_pages holes_B align_B tail_copies slots_left",
        mixtures,
    )
    csvout(
        "guards",
        "protected suffix gross144 net144_meta16 gross148 net148_meta16 after_code2k144 extra_sector144 extra_sector148",
        [
            [
                n,
                256 - n,
                144 * (256 - n),
                144 * max(0, 240 - n),
                148 * (256 - n),
                148 * max(0, 240 - n),
                max(0, 144 * (240 - n) - 2048),
                max(0, 143 * (240 - n) - 3840),
                max(0, 147 * (240 - n) - 3840),
            ]
            for n in (256, 192, 128, 80)
        ],
    )
    (HERE / "tests.json").write_text(json.dumps(tests, indent=2) + "\n")
    print(
        "PASS",
        tests["saves"],
        tests["power_cuts"],
        tests["catalog_cuts"],
        tests["basic_pages"],
        tests["resources"],
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--quad", type=Path)
    parser.add_argument("--problematik", type=Path)
    a = parser.parse_args()
    run(a.quad, a.problematik)
