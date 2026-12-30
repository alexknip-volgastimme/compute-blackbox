"""Verify every allocated section, its load address and the emitted file bytes."""
from pathlib import Path
import struct
import sys

out = Path(sys.argv[1])
base = 0x02000120
slot_end = base + (int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x9D740)
app_ranges = {
    ".text": (base, slot_end), ".ram_text": (0x1C5E000, 0x1C74000),
    ".fx_pool": (0x1C20000, 0x1C5E000),
    ".fx_states": (0x1C5E000, 0x1C74000),
    ".ble": (0x1C04000, 0x1C07F00),
    ".data": (0x1C08000, 0x1C20000), ".bss": (0x1C08000, 0x1C20000),
    ".noinit": (0x1C7C000, 0x1C7FD50),
}


def check(stem, binary, ranges, origin, limit):
    elf = (out / (stem + ".elf")).read_bytes()
    image = (out / binary).read_bytes()
    assert elf[:6] == b'\x7fELF\x01\x01'
    entry, phoff, shoff = struct.unpack_from("<III", elf, 24)
    assert entry == origin
    _, phsize, phnum, shsize, shnum, stridx = struct.unpack_from("<6H", elf, 40)
    sections = [struct.unpack_from("<10I", elf, shoff + i * shsize) for i in range(shnum)]
    segments = [struct.unpack_from("<8I", elf, phoff + i * phsize) for i in range(phnum)]
    strings = sections[stridx][4]
    ends = []
    for nameoff, typ, flags, addr, offset, size, *_ in sections:
        if not (flags & 2 and size):
            continue
        name = elf[strings + nameoff:].split(b'\0', 1)[0].decode()
        lo, hi = ranges[name]
        assert lo <= addr and addr + size <= hi, (name, hex(addr), size)
        if typ == 8:  # SHT_NOBITS
            continue
        seg, = [s for s in segments if s[0] == 1 and s[2] <= addr and addr + size <= s[2] + s[4]]
        load = seg[3] + addr - seg[2]
        assert origin <= load and load + size <= limit
        at = load - origin
        assert image[at:at + size] == elf[offset:offset + size], name
        ends.append((at, at + size))
    ends.sort()
    assert ends[0][0] == 0 and ends[-1][1] == len(image)
    assert all(a[1] <= b[0] for a, b in zip(ends, ends[1:]))


check("compute", f"COMPUTE-{sys.argv[3]}.bin", app_ranges, base, slot_end)
if sys.argv[4:] == ["--app-only"]:
    print("Verified ELF entry, memory bounds and every loadable byte of app.")
else:
    loader = (0x1C0A800, 0x1C0A800 + 0x14000)
    check("loader", "loader.bin", dict.fromkeys((".text", ".bss"), loader), *loader)
    print("Verified ELF entry, memory bounds and every loadable byte of app and RAM loader.")
