#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Offline Black Box recovery. All offsets are physical, end exclusive."""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
from binascii import crc_hqx
from dataclasses import dataclass
from pathlib import Path

import pxpkg
import recovery_usb as usb

SIZE, BLOCK = usb.FLASH_SIZE, usb.SECTOR
HEAD = 0x4000
MAGIC = b"CNOR0001"
OTA = (0xE0000, 0xE5000)
BANK = (0xBF000, 0xFD000)
# No profile can override these exclusions. BT pairing records are user data.
PROTECTED = ((0, HEAD), (0xA3000, 0xBF000), (0xFD000, SIZE))
# Only the audited legacy allocation is currently enabled. A new source layout
# can return to this target without knowing its app or library size.
LAYOUTS = {"legacy-1": ((HEAD, 0xA3000), BANK)}
FACTORY = {
    "BlackBox_021": ("1dc7bc50db2b8ac3468509a8c43eb871fead262ebe7727e28e4df882fad5bb87", 0x9F000)
}
# Official M-EFCS files, hashes cross-checked with OpenPocket blackbox_v21_factory.py.
ASSETS = {
    "blackbox_am4_ampCab.bin": (0x3C000, "7e77ce724e53b8880415b5f3c40e60b5760a49ea110012931beeab6b93e7ec0d"),
    "blackbox_am4_preset.bin": (7370, "a76c5a3b710b38ee0d3859977987ebb29d50dee3e10527ef73c09accc9194467"),
}


def check(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).digest()


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def crc(data):
    return crc_hqx(data, 0)


def decode(data):
    result = bytearray(data)
    pxpkg.enc(result, 0, len(result))
    return bytes(result)


def descriptor(data, name):
    check(len(data) == 32 and crc(data[2:]) == u16(data, 0) and
          data[16:].split(b"\0")[0] == name, f"Bad JLFS descriptor: {name.decode()}")
    return struct.unpack_from("<HII", data, 2)


def boot_profile(raw):
    check(len(raw) >= HEAD, "Truncated flash head")
    head = decode(raw[:32])
    check(crc(head[2:]) == u16(head, 0), "Invalid flash header")
    boot_crc, start, size = descriptor(decode(raw[32:64]), b"uboot.boot")
    cfg_crc, cfg, length = descriptor(decode(raw[64:96]), b"isd_config.ini")
    _, app, _ = descriptor(decode(raw[96:128]), b"app_dir_head")
    _, key, span = descriptor(decode(raw[128:160]), b"key_mac")
    check(app == HEAD and start == 0xA0 and size >= 96 and start+size <= cfg
          and length >= 34 and cfg+length <= HEAD and (key, span) == (0xFF000, BLOCK),
          "Unsupported boot layout (requires application at 0x4000)")
    header = decode(raw[start:start+16])
    payload = decode(raw[start+16:start+size])
    check(struct.unpack_from("<HHII", header) == (1, size-16, 0x1C02000, 16)
          and crc(header[:14]) == u16(header, 14) and crc(payload) == u16(header, 12)
          and crc(header+payload) == boot_crc, "SPL integrity check failed")
    config = raw[cfg:cfg+length]
    check(crc(config) == cfg_crc and crc(config[:32]) == u16(config, 32)
          and pxpkg.chipkey_decode(config[:32]) == pxpkg.KEY, "Incompatible chip configuration")
    return size


def identity(raw):
    """Bind to the physical head, factory RF records, BTIF and key_mac.
    Refuse blank identifiers. The shared SFC key alone cannot identify a pedal.
    """
    check(len(raw) == SIZE, "Expected a complete 1 MiB NOR")
    boot_profile(raw)
    area = raw[0xBD000:0xBE000]
    check(area[:4] == bytes.fromhex("55aaaa55"), "Unknown RF calibration layout")
    pos, records = 4, {}
    while pos+4 <= BLOCK and area[pos:pos+4] != b"\xff"*4:
        field = int.from_bytes(area[pos+1:pos+4], "little")
        length = field >> 12
        payload = area[pos+4:pos+4+length]
        check(length and len(payload) == length and crc(payload) & 255 == area[pos],
              "Invalid RF calibration record")
        records[field & 4095] = payload
        pos += 4 + length
    for record, length in ((106, 2), (107, 7), (108, 20), (187, 68)):
        check(len(records.get(record, b"")) == length, "Incomplete RF calibration")
    check(crc(records[187][:64]) == u16(records[187], 64), "Damaged RF calibration")
    check(len(set(raw[0xBE000:0xBE00A])) > 1, "Missing BTIF identity")
    return digest(raw[:HEAD] + area + raw[0xBE000:0xBF000] + raw[0xFF000:])


def application(raw):
    # Read the JLFS extent before decoding the rest. Never derive write rights from it.
    prefix = bytearray(raw[HEAD:HEAD+32])
    pxpkg.sfc(prefix, 0, len(prefix), 0, pxpkg.KEY)
    expected, entry, size = descriptor(prefix, b"app_area_head")
    check(entry == 0x02000120 and 64 <= size <= min(len(raw), 0xA3000)-HEAD, "Unknown app extent")
    limit = 0x40000 if size < 0x40000-HEAD else 0xA3000
    area = bytearray(raw[HEAD:limit])
    pxpkg.sfc(area, 0, len(area), 0, pxpkg.KEY)
    check(crc(area[32:size]) == expected, "Application area CRC mismatch")
    expected, offset, length = descriptor(area[32:64], b"app.bin")
    check(offset == 0x120 and length and offset+length <= size, "Invalid application bounds")
    app = area[offset:offset+length]
    check(crc(app) == expected, "Application CRC mismatch")
    check(length == pxpkg.APP_SLOT or limit == 0x40000, "JLFS crosses storage boundary")
    checksum, pos, n = descriptor(area[64:96], b"cfg_tool.bin")
    check(pos == offset+length and n and pos+n == size and crc(area[pos:size]) == checksum,
          "Invalid configuration tool")
    checksum, pos, n = descriptor(area[size:size+32], b"cfg")
    check(pos == 32 and n >= 64 and size+n <= len(area) and crc(area[size+32:size+n]) == checksum,
          "Invalid nested configuration")
    checksum, pos, span = descriptor(area[size+32:size+64], b"eq_cfg_hw.bin")
    check(pos == 64 and span and pos+span == n and crc(area[size+pos:size+n]) == checksum,
          "Invalid hardware configuration")
    for i, region in enumerate(pxpkg.REGIONS):
        check(area[96+i*32:128+i*32] == pxpkg.entry(0xFFFF, *region), "Unknown legacy partition map")
    return app, length


def lib5_identity(raw):
    """Recognize native packed layouts for read-only recovery diagnostics."""
    _, start, _ = descriptor(decode(raw[96:128]), b"app_dir_head")
    if start not in (0x4000, 0x6000):
        return None
    area = bytearray(raw[start:0x54000])
    pxpkg.sfc(area,0,len(area),0,pxpkg.KEY)
    expected, entry, end = descriptor(area[:32], b"app_area_head")
    if entry != 0x02000120 or not 0x120 <= end <= len(area) or crc(area[32:end]) != expected:
        return None
    modern = start == 0x6000
    profile = b"Modern" if modern else b"Legacy"
    for generation, boundary, tag in ((5, 0x48000, 5), (6, 0x54000, 7)):
        if end > boundary - start or struct.unpack_from("<I", area, 40)[0] != boundary - start - 0x8c0:
            continue
        loader = f"UFS{tag + int(modern)}".encode()
        layout = f"LIB{generation}"
        marker = rb"COMPUTE\|([^|\x00]+)\|" + profile + rb"\|" + layout.encode() + rb"\|1\.4\|[0-9a-f]{12,40}\x00"
        found = re.search(marker, area[:end])
        if found and loader in area[:end]:
            return f"COMPUTE {found[1].decode()} {profile.decode()} {layout}"
    return None


def describe(raw):
    try:
        packed=lib5_identity(raw)
    except ValueError:
        packed=None
    if packed:
        return packed,packed.split()[-1]
    try:
        app, length = application(raw)
    except ValueError:
        return "Unknown or interrupted firmware", None
    build = re.search(rb"m\d+-[a-z0-9-]+-\d+\x00", app)
    if re.search(rb"OP-PRODUCT:BlackBox_97[012]\x00", app) and b"COMPUTE " in app:
        name = build[0][:-1].decode() if build else "COMPUTE"
        layout = "legacy-1" if length in (0x3A740, 0x3B740, 0x9D740) else None
        return f"Custom {name} (factory bank may be incomplete)", layout
    if b"OP-PRODUCT:" in app:
        return "Third-party firmware", None
    return "Possible stock firmware, verify against official FWSC", None


def archive(raw, jedec):
    check(len(raw) == SIZE and jedec & 255 == 20, "Wrong flash capacity")
    body = MAGIC + struct.pack("<I", jedec) + raw
    return body + digest(body)


def unpack(data, raw_hash=None):
    if len(data) == SIZE:
        check(raw_hash and digest(data).hex() == raw_hash.lower(),
              "Raw BIN requires the original --sha256 from capture")
        return data, None
    check(len(data) == SIZE+44 and data.startswith(MAGIC) and digest(data[:-32]) == data[-32:],
          "Device backup format, size or SHA-256 mismatch")
    jedec = struct.unpack_from("<I", data, 8)[0]
    check(jedec & 255 == 20, "Wrong flash capacity")
    return data[12:-32], jedec


def save_verified(folder, raw, jedec):
    try:
        folder.mkdir(mode=0o700, parents=True)
    except FileExistsError:
        check(folder.is_dir(), "Invalid backup directory")
    else:
        if getattr(os, "geteuid", lambda: 1)() == 0 and os.environ.get("SUDO_UID"):
            os.chown(folder, int(os.environ["SUDO_UID"]), int(os.environ["SUDO_GID"]))
    with tempfile.NamedTemporaryFile(dir=folder, prefix="COMPUTE-", suffix=".compute-device",
                                     delete=False) as out:
        path = Path(out.name)
        out.write(archive(raw, jedec))
        out.flush()
        os.fsync(out.fileno())
    check(unpack(path.read_bytes()) == (raw, jedec), "Local backup readback failed")
    if getattr(os, "geteuid", lambda: 1)() == 0 and os.environ.get("SUDO_UID"):
        os.chown(path, int(os.environ["SUDO_UID"]), int(os.environ["SUDO_GID"]))
    print(f"Verified local snapshot {path} · NOR SHA-256 {digest(raw).hex()}")
    return path


def factory_image(package):
    check(960 <= len(package) <= 2*SIZE, "Invalid FWSC size")
    tag = pxpkg.product_of(package)
    check(tag in FACTORY, "Unqualified factory version or incompatible layout")
    sha, size = FACTORY[tag]
    check(digest(package).hex() == sha, "Unrecognized official FWSC checksum")
    logical = b"".join(package[i:i+47] for i in range(0, 960, 48)) + package[960:]
    header = decode(logical[:64])
    count = u16(header, 8)
    check(1 <= count <= 11 and header[16:22] == b"AC791N" and crc(header[2:]) == u16(header, 0)
          and crc(logical[64:64+80*count]) == u16(header, 2), "Invalid UFW header")
    for i in range(count):
        entry = decode(logical[64+80*i:144+80*i])
        if u16(entry, 0) or entry[64:].split(b"\0")[0] != b"flash.bin":
            continue
        offset, length = struct.unpack_from("<II", entry, 8)
        image = logical[offset:offset+length]
        check(length == len(image) == size and size % BLOCK == 0 and HEAD < size <= 0xA3000
              and crc(image) == u16(entry, 4), "Invalid factory image")
        boot_profile(image)
        return image
    raise ValueError("Missing factory flash.bin")


def factory_bank(source):
    """Read just the two official members. No extraction to disk or executable launch."""
    parts = []
    if source.is_dir():
        for name, (size, _) in ASSETS.items():
            matches = list(source.rglob(name))
            check(len(matches) == 1 and matches[0].stat().st_size == size,
                  f"Expected one matching {name} in M-EFCS")
            parts.append(matches[0].read_bytes())
    else:
        with zipfile.ZipFile(source) as package:
            for name, (size, _) in ASSETS.items():
                matches = [m for m in package.infolist() if Path(m.filename).name == name]
                check(len(matches) == 1 and matches[0].file_size == size,
                      f"Missing or ambiguous {name} in M-EFCS ZIP")
                parts.append(package.read(matches[0]))
    for data, (size, sha) in zip(parts, ASSETS.values()):
        check(len(data) == size and digest(data).hex() == sha, "Wrong M-EFCS sound bank hash")
    return b"".join(parts)


def verify_legacy_backup(raw, current, official=None):
    """Mandatory readback gate for migration and for returning to a legacy target."""
    check(identity(raw) == identity(current), "Device fingerprint differs")
    if official is not None:
        check(raw[:len(official)] == official, "Backup does not match the verified factory image")
    else:
        check(describe(raw)[1] == "legacy-1", "Unsupported or damaged backup layout")
    check(not active_update(raw), "Backup contains a pending update")
    for offset in (0xE7000, 0xE8000):
        check(raw[offset:offset+4] != b"\x55\xaa\xaa\x55", "Alternate RF area requires manual review")


def active_update(raw):
    # SPL checks the last page of sectors, including those outside COMPUTE staging.
    found = None
    for at in range(0xA3F00, 0xFF000, BLOCK):
        if u16(raw, at+6) == 0x5441 and u16(raw, at) and crc(raw[at+2:at+80]) == u16(raw, at):
            check(found is None, "Multiple pending OTA records")
            found = at
    return found


def require_migration_backup(path, current, jedec):
    """No extended-layout writer exists yet. Its entry point must call this first."""
    raw, chip = unpack(path.read_bytes())
    verify_legacy_backup(raw, current)
    check(chip == jedec and raw == current, "Create a fresh verified backup before migration")


@dataclass(frozen=True)
class Plan:
    target: bytes
    sectors: tuple

    def holds(self, address, length):
        base = address - address % BLOCK
        return (0 < length <= BLOCK and address+length <= base+BLOCK and base in self.sectors
                and not any(lo <= base < hi for lo, hi in PROTECTED))


def plan(current, *, backup=None, official=None, bank=None):
    identity(current)
    for offset in (0xE7000, 0xE8000):
        check(current[offset:offset+4] != b"\x55\xaa\xaa\x55", "Alternate RF area requires manual review")
    pending = active_update(current)
    if pending:
        check(pending == 0xE4F00 and struct.unpack_from("<I", current, pending+72)[0] == OTA[0],
              "Foreign OTA staging")
    target = bytearray(current)
    if backup is not None:
        verify_legacy_backup(backup, current, official)
        for lo, hi in LAYOUTS["legacy-1"]:
            target[lo:hi] = backup[lo:hi]
    else:
        check(official and official[:HEAD] == current[:HEAD],
              "Factory SPL/configuration differs from device. Head replacement is forbidden")
        check(HEAD < len(official) <= 0xA3000 and len(official) % BLOCK == 0, "Invalid factory extent")
        target[HEAD:len(official)] = official[HEAD:]
        if bank is not None:
            check(len(bank) == 0x3C000+7370, "Incomplete factory bank")
            target[BANK[0]:BANK[0]+len(bank)] = bank
        # Invalidate only a pending COMPUTE update, never boot a stale staging record.
        if bank is None and pending:
            target[0xE4F00:0xE5000] = b"\xff"*256
    check(not active_update(target), "Target contains an update record")
    for lo, hi in PROTECTED:
        check(current[lo:hi] == target[lo:hi], "Protected range would change")
    changed = [a for a in range(0, SIZE, BLOCK) if target[a:a+BLOCK] != current[a:a+BLOCK]]
    # Remove a pending pointer before touching the loader it references.
    # Publish the application directory last. After interruption re-plan from NOR.
    changed.sort(key=lambda a: (-1 if pending and a == 0xE4000 else int(a == HEAD), -a))
    return Plan(bytes(target), tuple(changed))


def capture(dev, chip):
    first = dev.read_range(0, SIZE, chip.io)
    second = dev.read_range(0, SIZE, chip.io)
    check(len(first) == SIZE and first == second and digest(first) == digest(second),
          "NOR read passes disagree or incomplete")
    return first


def apply(dev, chip, operation):
    usb.require_writer(chip)
    dev.window = operation
    try:
        for index, address in enumerate(operation.sectors, 1):
            check(operation.holds(address, BLOCK), "Sector outside approved plan")
            dev.write_sector(address, operation.target[address:address+BLOCK])
            print(f"Verified {index}/{len(operation.sectors)}", flush=True)
    finally:
        dev.window = None
    after = dev.read_range(0, SIZE, chip.io)
    check(after == operation.target and digest(after) == digest(operation.target),
          "Full NOR verification failed. Re-enter ROM and repeat using the original files.")
    print("Verified all 1 MiB, including protected areas")


# Only an original, direct LIB5/LIB6 archive verified before USB attachment
# can authorize a native replay. Live firmware can be partially erased.
NATIVE_CHIPS = (0x856014, 0xEF4014, 0xC84014, 0xC22014)
NATIVE_PRESERVE = frozenset((0x9A, 0xA3, 0xA5, *range(0xBA, 0xBF), 0xDF, 0xE6, 0xEE, 0xEF))


@dataclass(frozen=True)
class NativePlan:
    target: bytes
    sectors: tuple
    start: int

    def holds(self, address, length):
        base = address - address % BLOCK
        return (0 < length <= BLOCK and address + length <= base + BLOCK and
                self.start <= base < 0xFD000 and base // BLOCK not in NATIVE_PRESERVE and
                base in self.sectors)


def native_backup(data):
    backup, saved_id = unpack(data)
    check(saved_id in NATIVE_CHIPS and not active_update(backup), "Unsupported NOR or pending service")
    check(backup[OTA[0]:OTA[1]] == b"\xff" * (OTA[1]-OTA[0]), "Not a direct idle capture")
    result = subprocess.run(["node", str(Path(__file__).with_name("native_backup.mjs"))],
                            input=data, capture_output=True, timeout=60)
    check(not result.returncode and result.stdout == b"verified",
          "Cannot verify native backup, installed package or library against this checkout")
    return backup, saved_id


def native_plan(current, backup, chip_id, saved_id):
    check(saved_id == chip_id and chip_id in NATIVE_CHIPS and len(current) == len(backup) == SIZE,
          "Snapshot size or JEDEC mismatch")
    _, start, _ = descriptor(decode(backup[96:128]), b"app_dir_head")
    check(start in (0x4000, 0x6000) and current[:start] == backup[:start], "SPL/config mismatch")
    check(not active_update(backup) and backup[OTA[0]:OTA[1]] == b"\xff" * (OTA[1]-OTA[0]),
          "Not a direct idle capture")
    pending = active_update(current)
    if pending:
        check(pending == 0xE4F00 and struct.unpack_from("<I", current, pending+72)[0] == OTA[0],
              "Foreign OTA staging")
        stage = subprocess.run(["node", str(Path(__file__).with_name("native_backup.mjs")),
                                "stage", str(int(start == 0x6000))],
                               input=current[OTA[0]:OTA[1]], capture_output=True, timeout=30)
        check(not stage.returncode and stage.stdout == b"verified", "Unknown active RAM service")
    changed = [a for a in range(0, SIZE, BLOCK) if current[a:a+BLOCK] != backup[a:a+BLOCK]]
    check(all(current[a:a+4] != b"\x55\xaa\xaa\x55" for a in changed),
          "Possible live RF journal in a sector scheduled for replacement")
    # Invalidate the app even if only user data changed. After this barrier
    # retire OTA, restore data, then directories and application body.
    if changed and start not in changed:
        changed.append(start)
    changed.sort(key=lambda a: (0 if a == 0xE4000 else 4 if a == start else
                                3 if a < 0x54000 else 2 if a in (0xBF000, 0xC0000) else 1, -a))
    op = NativePlan(backup, tuple(changed), start)
    check(all(op.holds(a, BLOCK) for a in changed), "Protected sector differs from the original capture")
    return op


def apply_native(dev, chip, op):
    """Only for a verified direct backup. Re-enter ROM after interruption."""
    start = op.start
    check(op.sectors and op.sectors[-1] == start and op.holds(start, BLOCK), "Missing publication barrier")
    dev.window = op
    try:
        dev.erase_sector(start)
        check(dev.read_range(start, BLOCK, chip.io) == b"\xff" * BLOCK, "Cannot invalidate app head")
        for index, address in enumerate(op.sectors[:-1], 1):
            check(op.holds(address, BLOCK), "Native sector outside approved plan")
            dev.write_sector(address, op.target[address:address+BLOCK])
            print(f"Verified {index}/{len(op.sectors)}", flush=True)
        for offset in range(start + usb.IO, start + BLOCK, usb.IO):
            dev.flash_write(offset, op.target[offset:offset+usb.IO])
        # WL82 transfers two 256-byte pages per write. Keep both erased
        # through verification, then issue one command. This is NOT atomic:
        # after a cut in that command independent ROM access may be needed.
        image = dev.read_range(0, SIZE, chip.io)
        check(image == op.target[:start] + b"\xff" * usb.IO + op.target[start+usb.IO:],
              "NOR differs before application publication")
        dev.flash_write(start, op.target[start:start+usb.IO])
        check(dev.read_range(0, SIZE, chip.io) == op.target, "Incomplete native restore. Re-enter ROM.")
    finally:
        dev.window = None
    print("Application published and all 256 sectors verified")


def probe_layout(current, backup, chip_id, saved_id):
    """Read-only bench comparison. Never authorize a write or infer cold ROM entry."""
    check(saved_id == chip_id and len(current) == len(backup) == SIZE, "Snapshot size or JEDEC mismatch")
    _, start, _ = descriptor(decode(backup[96:128]), b"app_dir_head")
    check(start in (0x4000, 0x6000), "Unknown application boundary")
    check(not active_update(backup) and not active_update(current), "Pending update or staged snapshot")
    check(current[:start] == backup[:start], "Boot region differs from the original backup")
    check(current[0xbd000:0xbf000] == backup[0xbd000:0xbf000] and
          current[0xff000:] == backup[0xff000:], "Radio, BTIF or key sector differs")
    changed = [a for a in range(0, SIZE, BLOCK) if current[a:a+BLOCK] != backup[a:a+BLOCK]]
    check(not changed, "NOR changed at " + ", ".join(f"{a:05x}" for a in changed))
    print(f"ROM read verified · app {start:#x} · boot SHA-256 {digest(current[:start]).hex()}")
    print("All 256 sectors match. Independent entry and boot-sector writes remain unverified.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["native-restore", "probe-layout", "inspect", "backup", "preflight", "restore", "legacy", "factory", "check"])
    parser.add_argument("file", nargs="?", type=Path, help="Device backup, raw BIN or factory FWSC")
    parser.add_argument("--sha256", help="Original SHA-256 for raw BIN")
    parser.add_argument("--loader", type=Path, default=Path("wl82loader.bin"))
    parser.add_argument("--folder", type=Path, default=Path("device-backups"))
    parser.add_argument("--stock-proof", type=Path, help="Official FWSC to verify a stock backup")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--assets", type=Path, help="M-EFCS directory or ZIP")
    modes.add_argument("--firmware-only", action="store_true")
    parser.add_argument("--write", action="store_true", help="Apply changes after verified safety copy")
    args = parser.parse_args()
    backup = official = bank = saved_id = None
    if args.action != "factory" and (args.assets or args.firmware_only):
        parser.error("Bank selection is for factory only")
    if args.write and args.action not in ("native-restore", "restore", "legacy", "factory"):
        parser.error("This action is read-only")
    if args.stock_proof and args.action not in ("inspect", "restore"):
        parser.error("Stock proof is for inspect or restore only")
    if args.action == "native-restore":
        check(args.file and args.file.stat().st_size == SIZE+44, "Select a direct .compute-device archive")
        backup, saved_id = native_backup(args.file.read_bytes())
    elif args.action == "probe-layout":
        check(args.file and args.file.stat().st_size == SIZE+44, "Select a direct .compute-device archive")
        backup, saved_id = unpack(args.file.read_bytes())
    elif args.action in ("inspect", "restore", "legacy", "preflight"):
        check(args.file and args.file.stat().st_size in (SIZE, SIZE+44), "Select a full device backup")
        backup, saved_id = unpack(args.file.read_bytes(), args.sha256)
        name, layout = describe(backup)
        print(name, layout or "layout unverified", "· SHA-256", digest(backup).hex())
        if layout in ("LIB5", "LIB6"):
            check(args.action=="inspect", f"Use native Backup & Restore to write a {layout} snapshot.")
            print("Use probe-layout with the original .compute-device for read-only ROM comparison.")
            return
        if args.stock_proof:
            check(args.stock_proof.stat().st_size <= 2*SIZE, "Oversized FWSC")
            official = factory_image(args.stock_proof.read_bytes())
        verify_legacy_backup(backup, backup, official)
        print("AC791N-compatible legacy boot profile · PCB revision unknown")
        print("Valid device image" if not official else "Verified factory firmware, bank provenance unknown")
        if args.action == "inspect":
            return
    elif args.action == "factory":
        check(args.file and args.file.stat().st_size <= 2*SIZE, "Choose the official FWSC file")
        official = factory_image(args.file.read_bytes())
        check(args.assets or args.firmware_only, "Provide --assets or explicitly choose --firmware-only")
        if args.assets:
            bank = factory_bank(args.assets)
            print("Replaces firmware, installed library, presets, pairing and stock sound bank")
        else:
            print("Firmware only. Missing sounds can disable the entire factory bank.")
    elif args.file:
        parser.error("Unexpected input file")

    loader = args.loader.read_bytes()
    check(len(loader) == usb.LOADER_SIZE and digest(loader).hex() == usb.LOADER_SHA256,
          "Wrong RAM loader. See docs/RECOVERY.md")
    bus = usb.Libusb()
    if args.action == "check":
        print("Pinned RAM loader and libusb available")
        return
    msc = usb.wait_for_pedal(bus, print)
    try:
        dev = usb.Uboot(msc)
        chip = usb.attach(dev, loader, print)
        if args.write:
            usb.require_writer(chip)
        print("Reading NOR twice…", flush=True)
        current = capture(dev, chip)
        if args.action == "probe-layout":
            probe_layout(current, backup, chip.flash_id, saved_id)
            dev.run_app()
            return
        name, layout = describe(current)
        print("Current:", name, layout or "layout unverified")
        if args.action == "preflight":
            require_migration_backup(args.file, current, chip.flash_id)
            print("Verified fresh legacy snapshot for this device. No migration performed.")
            dev.run_app()
            return
        if args.action == "backup":
            path = save_verified(args.folder, current, chip.flash_id)
            try:
                require_migration_backup(path, current, chip.flash_id)
                print("Verified COMPUTE legacy backup for this pedal")
            except ValueError as error:
                print(f"Complete capture only, legacy restore not verified: {error}")
            if layout and not active_update(current):
                dev.run_app()
            return
        check(saved_id in (None, chip.flash_id), "JEDEC mismatch")
        if args.action == "native-restore":
            operation = native_plan(current, backup, chip.flash_id, saved_id)
        else:
            operation = plan(current, backup=backup, official=official, bank=bank)
        print(f"{len(operation.sectors)} differing sectors")
        if operation.sectors:
            print("Erase + verify (4 KiB each):", " ".join(f"{a:05x}" for a in operation.sectors))
        if args.write and operation.sectors:
            save_verified(args.folder, current, chip.flash_id)
            dev.keepalive()
            if args.action == "native-restore":
                apply_native(dev, chip, operation)
            else:
                apply(dev, chip, operation)
        elif not args.write:
            print("Dry run only. Re-enter ROM with --write to apply.")
        if args.write or (args.action != "native-restore" and layout and not active_update(current)):
            dev.run_app()
    finally:
        msc.close()


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, struct.error, zipfile.BadZipFile, RuntimeError,
            usb.GuardError, usb.RescueError, usb.ScsiError) as exc:
        sys.exit(f"Recovery stopped: {exc}")
