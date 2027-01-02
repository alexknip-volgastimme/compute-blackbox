"""Create initial NOR sectors and preset banks for the selected firmware."""

from binascii import crc_hqx, crc32
import struct
from pathlib import Path

CLOCK_MODES = ("off", "auto", "on")
PROFILES = (8, 16, 32, 64, 128)
LIBRARY = 0x40000
PRESETS = 0x90000
SECTOR = 4096
PAYLOAD = SECTOR - 256


def prepare(
    paths,
    dma,
    scenes=None,
    mappings=(),
    parallel=False,
    bindings=None,
    reamp=False,
    parameters=None,
    presets=(),
    legacy=False,
    overclock="off",
    ir=None,
    long_tap_mute=True,
    midi_bpm=False,
    library_modules=(),
    dsp_limit=90,
    llp6=False,
):
    if legacy and not long_tap_mute:
        raise ValueError("legacy presets default to long tap mute")
    route = parallel if isinstance(parallel, list) else None
    if route is not None:
        if len(route) not in (4,8) or any(type(x) != int for x in route):
            raise ValueError("expected [pre, mid, end, balance] or [pre, mid, end, mode, volA, panA, volB, panB]")
        pre, mid, end = route[:3]
        balance = route[3] if len(route)==4 else 50
        if len(route)==8 and (route[3] not in (1,2,3) or any(not 0<=v<=200 for v in route[4:])):
            raise ValueError("invalid Split/Merge controls")
        if not (0 <= pre <= mid <= end <= 16 and pre < end and 0 <= balance <= 100):
            raise ValueError("invalid routing")
    if len(paths) > 16 or (route is None and parallel and len(paths) > 2):
        raise ValueError("too many slots for this routing")
    # One working preset in A1. All other sectors retain their erased value.
    flash = bytearray([255]) * (0x9B000 - LIBRARY)
    directory = bytearray(12 + 78 * 40 + 80 + 4)
    struct.pack_into("<3I", directory, 0, 0x3242494C, 1, 0xFFFFFFFE)
    preset = bytearray(444)
    slot_files = []
    modules = {}
    sector = 2

    def install(entry, data, ident, version, kind, name):
        nonlocal sector
        if entry >= 78:
            raise ValueError("library directory is full")
        struct.pack_into("<IIIIHBB20s", directory, 12 + 40 * entry, ident, version,
                         1, int.from_bytes(data[-4:], "little"), len(data), 0, kind, name)
        for off in range(0, len(data), PAYLOAD):
            if sector >= 80:
                raise ValueError("library is full")
            page = data[off : off + PAYLOAD]
            flash[sector * SECTOR : sector * SECTOR + len(page)] = page
            directory[12 + 78 * 40 + sector] = entry + 1
            sector += 1

    for slot, path in enumerate([*paths, *library_modules]):
        data = Path(path).read_bytes()
        if not 68 <= len(data) <= 65534 or data[:4] != b"LLFX":
            raise ValueError(f"invalid LLFX file {path}")
        size, ident, version = struct.unpack_from("<III", data, 8)
        (checksum,) = struct.unpack_from("<I", data, len(data) - 4)
        if size != len(data) or checksum != crc32(data[:-4]):
            raise ValueError(f"invalid LLFX size or CRC in {path}")
        if data[6] >= 6 and not llp6:
            raise ValueError("LLFX ABI 1.6 requires a 0.9.0 image with LLP6 storage")
        if ident in modules and data != modules[ident]:
            raise ValueError("two different modules have the same ID")
        if ident not in modules:
            entry = len(modules)
            modules[ident] = data
            install(entry, data, ident, version, 0, data[40:60])
        if slot >= len(paths):
            continue
        slot_files.append(data)
        struct.pack_into("<I", preset, 32 + slot * 24, ident)
        if bindings is not None:
            preset[32 + slot * 24 + 23] = 128 | bindings[slot]
    if bindings is not None:
        for slot in range(len(paths), 16):
            preset[32 + slot * 24 + 23] = 128
    if ir is not None:
        data = Path(ir).read_bytes()
        if (not 172 <= len(data) <= 33112 or data[:4] != b"LIR1"
                or int.from_bytes(data[-4:], "little") != crc32(data[:-4])):
            raise ValueError(f"invalid cabinet IR {ir}")
        slot = struct.unpack_from("<H", data, 6)[0]
        install(len(modules), data, slot + 1, 1, 1, data[20:40])
    masks = scenes if scenes is not None else [(1 << len(paths)) - 1] * 4
    if len(masks) != 4 or any(not 0 <= v < 1 << len(paths) for v in masks):
        raise ValueError("scene masks must select installed slots")
    if len(mappings) > 8:
        raise ValueError("LLP2 supports eight MIDI mappings")
    cc_seen = {16}
    ranges = bytearray(36)
    extended = route is not None and len(route)==8
    for i, mapping in enumerate(mappings):
        cc, slot, control, *flags = mapping
        kind = 2 if flags[:1] == ["stable"] else 1
        if kind == 2:
            flags = flags[1:]
        if flags:
            if kind == 1 and control == 8:
                if flags != ["toggle"]:
                    raise ValueError("expected toggle for bypass")
            elif len(flags) == 2 and all(type(n) is int and 0 <= n <= 65535 for n in flags):
                struct.pack_into("<HH", ranges, 4*i, *flags)
            else:
                raise ValueError("expected raw minimum and maximum")
            ranges[32] |= 1 << i
        extended |= bool(flags) or cc in cc_seen
        if (not 0 <= cc <= 127
                or not 0 <= slot < len(paths) or not 0 <= control <= (511 if llp6 and kind==2 and slot_files[slot][4]&32 else 255 if slot_files[slot][4]&64 else 191 if kind==2 else 192 if slot_files[slot][33] in (4, 6) else 128)):
            raise ValueError("invalid CC mapping")
        cc_seen.add(cc)
        struct.pack_into("4B", preset, 4 * i, kind+(control>>8), cc, slot, control&255)
    struct.pack_into(
        "<4H12B4H",
        preset,
        416,
        *masks,
        0,
        int(bool(parallel)),
        0 if dma == "minimal" else PROFILES.index(dma) + 1,
        dsp_limit,
        0,
        0,
        0,
        0,
        0,
        16,
        (2 if reamp else 0) | (4 if midi_bpm else 0) | (CLOCK_MODES.index(overclock) << 6),
        120,
        0x47FF,
        0xFB20,
        0x8FE0,
        0xC31F,
    )
    if route is not None:
        if len(route)==8:
            mode, vol, pan, other, right = route[3:]
            preset[424] |= mode<<2 | 16 | (vol>>7)<<5
            preset[425] |= (vol&127)<<1
            ranges[33:] = bytes([pan,other,right])
        else:
            preset[425] |= (balance + 1) << 1
        preset[426] |= pre << 3
        preset[430] |= mid << 3
        preset[431] |= end << 3
    expanded = extended or any(data[4]&64 for data in slot_files)
    wide_slots = {i: {} for i, data in enumerate(slot_files) if data[4]&64 or data[33] in (4,6)}
    if llp6:
        preset.extend(bytes(768))
        preset.extend(ranges)
    elif wide_slots or extended:
        if legacy:
            raise ValueError("extended snapshots require LLP3 or LLP4")
        preset.extend(bytes(256 if expanded else 128))
        if extended:
            preset.extend(ranges)
        flash.extend(bytes([255]) * (0xa1000 - 0x9b000))
    set_parameters(preset, slot_files, {**wide_slots, **{int(k): v for k, v in (parameters or {}).items()}})
    entries = {0: preset}
    for entry in presets:
        index = entry["index"]
        if type(index) != int or not 1 <= index < 40 or index in entries:
            raise ValueError("additional presets need a unique index in 1..39")
        next_preset = bytearray(preset)
        if "scenes" in entry:
            masks = entry["scenes"]
            if len(masks) != 4 or any(not 0 <= mask < 1 << len(paths) for mask in masks):
                raise ValueError("preset scene masks must select installed slots")
            struct.pack_into("<4H", next_preset, 416, *masks)
        if "dma" in entry:
            next_preset[426] = (preset[426] & 248) | (0 if entry["dma"] == "minimal" else PROFILES.index(entry["dma"]) + 1)
        if "overclock" in entry:
            next_preset[434] = (next_preset[434] & 63) | (CLOCK_MODES.index(entry["overclock"]) << 6)
        set_parameters(next_preset, slot_files, entry.get("parameters", {}))
        entries[index] = next_preset
    if llp6:
        struct.pack_into("<I",directory,len(directory)-4,crc_hqx(directory[4:-4],0))
        flash[:len(directory)] = directory
        return flash, sorted(entries.items())
    records = [(directory, 0)]
    size = 736 if extended else 700 if expanded else 572 if wide_slots else 436 if legacy else 444
    for group in sorted({index // 8 for index in entries}):
        bank = bytearray(20 + 8 * size)
        mask = 0
        for index, instance in entries.items():
            if index // 8 == group:
                offset = 16 + index % 8 * size
                bank[offset : offset + size] = instance[:size]
                mask |= 1 << (index % 8)
        # A1 has the newest generation, so the firmware selects it after boot.
        struct.pack_into(
            "<4I",
            bank,
            0,
            ((group + 1) << 24 | (0x355842 if extended else 0x345842 if expanded else 0x335842)) if wide_slots or extended else 0x31504C4C if legacy else 0x32504C4C,
            2 if group == 0 else 1,
            mask,
            min(i for i in entries if i // 8 == group),
        )
        bank_offset = PRESETS - LIBRARY + 2 * group * SECTOR
        if not long_tap_mute:
            # First journal entry, after the 3572-byte base bank and palette.
            body = struct.pack("<II", 2 if group == 0 else 1, mask)
            struct.pack_into("<I8sI", flash, bank_offset + 3584, 0x3150544c, body, crc_hqx(body, 0))
        records.append((bank, bank_offset))
    for record, off in records:
        struct.pack_into("<I", record, len(record) - 4, crc_hqx(record[4:-4], 0))
        if off and (wide_slots or extended):
            group = (off - (PRESETS - LIBRARY)) // (2 * SECTOR)
            ext = 0x9b000 - LIBRARY + group * SECTOR
            flash[ext:ext + len(record) - 3572] = record[3572:]
            record = record[:3572]
        flash[off : off + len(record)] = record
    return flash


def set_parameters(preset, files, params):
    """Encode saved settings in the format read by llp_load, using module descriptors."""
    for index, overrides in params.items():
        slot = int(index)
        if not 0 <= slot < len(files):
            raise ValueError("parameter slot outside preset")
        data = files[slot]
        offset = 32 + 24 * slot
        count = data[32]
        packed = data[6] >= 4
        wide = bool(data[4] & 64)
        sequence = data[33] in (4, 6)
        snapshot = 64 if data[4]&32 else 32 if wide else 24 if sequence else 16
        meta = schema = 0
        if packed and data[4]&128:
            end = 68 + 24*count + struct.unpack_from("<I",data,64)[0]
            meta = end - struct.unpack_from("<H",data,end-2)[0]
            if wide:
                schema = data[meta+10+14*count]
        stable = bool(meta and count and data[meta+11])
        if (packed and 68 + 24 * count > len(data) - 4) or (
            not packed and (count > 8 or 64 + 16 * count > len(data) - 4)
        ):
            raise ValueError("invalid control table")
        labels = set()
        bits = 0
        for i in range(count):
            if packed:
                d = data[68 + 24 * i : 92 + 24 * i]
                name = d[:12].split(b"\0")[0].decode()
                if data[6]>=5 and d[19]==6 and data[68+24*(count-1)+19]==12:
                    name = "DIVISION"
                low, high, initial, step = struct.unpack_from("<3HB", d, 12)
            else:
                d = data[64 + 16 * i : 80 + 16 * i]
                name = d[: 8 if data[6] >= 2 else 12].split(b"\0")[0].decode()
                low, high, initial, step = struct.unpack_from(
                    "<3HB" if data[6] >= 2 else "4B", d, 8 if data[6] >= 2 else 12
                )
            labels.add(name)
            # Conditional controls can share their display name.
            key = f"#{i}"
            labels.add(key)
            value = overrides.get(key, overrides.get(name, initial))
            if type(value) != int or not low <= value <= high or not step or (value - low) % step:
                raise ValueError(f"invalid {name} value {value}")
            if packed:
                bit, width = data[meta+10+14*i:meta+12+14*i] if stable else d[20:22]
                bit |= (width&224)<<3
                width &= 31
                if not 0 < width <= 16 or bit + width > 8*snapshot or value >= (1 << width):
                    raise ValueError("invalid packed parameter")
                bits |= (value + int(stable and not schema)) << bit
            else:
                struct.pack_into("<H", preset, offset + 4 + 2 * i, value)
        if set(overrides) - labels:
            raise ValueError(f"unknown module controls: {set(overrides)-labels}")
        preset[offset + 20] = schema or count
        if packed:
            encoded = bits.to_bytes(snapshot, "little")
            preset[offset + 4 : offset + 20] = encoded[:16]
            if snapshot > 16:
                stride = 48 if len(preset)==1248 else 16 if len(preset)>=700 else 8
                extra = 444 + slot*stride
                preset[extra:extra+snapshot-16] = encoded[16:]
            preset[offset + 22] = ord("Y" if schema else "Q" if stable and sequence else "S" if stable else
                                       "Z" if snapshot==64 else "X" if wide else "W" if sequence else "N" if data[33]==3 else "P")
            if not preset[offset + 23] & 128:
                preset[offset + 23] = ord("4")


def unified_fixture(data,expanded=False,packed=False):
    """Expand a fresh, single-directory prepare() fixture for the V2 board."""
    flash = bytearray([255]) * (0xFD000 if expanded else 0xFB000)
    flash[LIBRARY:LIBRARY+len(data)] = data
    flash[0xC1000:0xC7000] = data[0x2000:0x8000]
    directory = bytearray(3044 if expanded else 2412)
    struct.pack_into("<3I", directory, 0, 0x3442494C if expanded else 0x3342494C, 1, 0xFFFFFFFE)
    if packed:
        pack_fixture(data,flash,directory)
    else:
        for i in range(78):
            directory[12+20*i:32+20*i] = data[12+40*i:32+40*i]
        owner=2892 if expanded else 2292
        directory[owner:owner+80] = data[3132:3212]
    struct.pack_into("<I", directory, len(directory)-4, crc_hqx(directory[4:-4], 0))
    for base in (0xBF000, 0xC0000):
        flash[base:base+len(directory)] = directory
    return flash[0x48000:]


def pack_fixture(data, flash, directory, lib6=False):
    resources = [*range(0xbf, 0xdf), *range(0xe7, 0xee), *range(0xf6, 0xfb)]
    pages = [*resources[:8], *range(0x48, 0x90), *resources[8:],
             0xe5, *range(0xf0, 0xf6), 0xfb, 0xfc, 0xa4, *range(0xa6, 0xba)]
    struct.pack_into("<I",directory,0,0x3542494C)
    if lib6:
        pages = [0xbf,0xc0,*range(0x54,0x9a),*range(0x9b,0xa1),0xa4,*range(0xa6,0xba),
                 *range(0xc1,0xdf),0xe5,*range(0xe7,0xee),*range(0xf0,0xfd)]
        struct.pack_into("<I",directory,0,0x3642494C)
    for page in pages[2:]:
        flash[page*SECTOR:(page+1)*SECTOR] = bytes([255])*SECTOR
    free = list(range(2,len(pages)))
    shared = {}

    def allocate(head, start=2):
        for i, index in enumerate(free):
            if index < start:
                continue
            page = pages[index]
            if head != b"\x55\xaa\xaa\x55" or not (0xa3<=page<0xbe or page in (0xe7,0xe8)):
                return free.pop(i)
        raise ValueError("library is full")

    owners = data[3132:3212]
    for i in range(78):
        ident, version, generation, crc, size, _, kind = struct.unpack_from("<IIIIHBB",data,12+40*i)
        if not ident:
            continue
        file = b"".join(data[s*SECTOR:s*SECTOR+PAYLOAD] for s, owner in enumerate(owners) if owner==i+1)[:size]
        full, tail = divmod(size,PAYLOAD)
        page = 1
        for j in range(full):
            block = file[j*PAYLOAD:(j+1)*PAYLOAD]
            page = allocate(block[:4],page+1)
            at = pages[page]*SECTOR
            flash[at:at+PAYLOAD] = block
            directory[2892+page] = i+1
        page = off = 0
        if tail:
            block = file[full*PAYLOAD:]
            page = max((key for key, n in shared.items() if n+tail<=PAYLOAD),
                       key=lambda key: (shared[key],-key),default=0)
            if not page:
                page = allocate(block[:4])
                shared[page] = 0
            off = shared[page]
            at = pages[page]*SECTOR+off
            flash[at:at+tail] = block
            shared[page] += (tail+15)&~15
            directory[2892+page] = 255
        struct.pack_into("<IIIIHBB",directory,12+20*i,ident,version,generation | kind<<30,crc,size,page,off//16)
    if not free:
        raise ValueError("library needs a transaction reserve")

    return pages, free


def lib6_fixture(data, llp6=False):
    """Prepare a fresh test NOR without relying on migration code."""
    from binascii import crc32
    if llp6:
        data, entries = data
    flash = bytearray([255])*0xfd000
    flash[0x9a000:0x9b000] = data[0x5a000:0x5b000]
    directory = bytearray(3384)
    struct.pack_into("<3I",directory,0,0x3642494c,1,0xfffffffe)
    struct.pack_into("<II",directory,3044,0x01900601,2)
    pages,free = pack_fixture(data,flash,directory,True)
    directory[2892+free.pop()] = 254
    if not llp6: entries = []
    for group in range(0 if llp6 else 5):
        off = 0x50000+group*8192
        if off+4096>len(data): break
        magic,gen,used,_ = struct.unpack_from("<4I",data,off)
        if magic==0xffffffff: continue
        stride = {0x355842:736,0x345842:700,0x335842:572,0x31504c4c:436,0x32504c4c:444}.get(magic,0)
        if not stride: stride = {0x355842:736,0x345842:700,0x335842:572}[magic&0xffffff]
        bank = data[off:off+3572]
        if stride>444:
            ext = 0x5b000+(magic>>24)*4096-4096
            bank += data[ext:ext+4096]
        for j in range(8):
            if not (used>>j)&1: continue
            body = bytearray(736)
            body[:stride] = bank[16+j*stride:16+(j+1)*stride]
            if stride==572:
                for k in reversed(range(16)):
                    body[444+16*k:460+16*k] = body[444+8*k:452+8*k]+bytes(8)
            if data[off+3584:off+3588]==b'LTP1': body[432]|=128
            entries.append((8*group+j,body))
    mask=0
    rows,head,body_size = (3,96,1248) if llp6 else (5,160,736)
    for g,start in enumerate(range(0,len(entries),rows)):
        pos=free.pop()
        directory[2892+pos]=254
        mask|=1<<g
        records=entries[start:start+rows]
        page=bytearray(3840)
        if llp6:
            struct.pack_into("<4sII4B",page,0,b'BNK7',1,g+2,g,len(records),0,0)
        else:
            struct.pack_into("<4sIBBQBBB",page,0,b'BNK6',1,g,len(records),g+2,entries[0][0],entries[0][0],1)
        for i,(slot,preset) in enumerate(records):
            appearance = (preset[424]&3) | ((preset[434]>>3)&7)<<2 | (preset[432]&64)>>1
            preset = bytearray(preset)
            preset[432] &= ~64
            struct.pack_into("<BHIB",page,(16 if llp6 else 24)+i*8,slot,body_size,crc32(preset),appearance)
            names=(40 if llp6 else 64)+16*i
            page[names:names+16]=preset[53:416:24]
            page[head+i*body_size:head+(i+1)*body_size]=preset
        struct.pack_into("<I",page,head-8,crc32(page[head:256]))
        struct.pack_into("<I",page,head-4,crc32(page[:head-4]))
        a=pages[pos]*4096
        flash[a:a+3840]=page
    struct.pack_into("<IBBBB7s",directory,3060,1,mask&255,7,mask>>8,2 if llp6 else 1,b'DEFAULT')
    struct.pack_into("<I",directory,3380,crc_hqx(directory[4:3380],0))
    for base in (0xbf000,0xc0000): flash[base:base+3384]=directory
    return flash[0x54000:]
