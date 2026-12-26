"""Check the generated FWSC with an independent CRC implementation."""
from binascii import crc_hqx
from hashlib import sha256
from pathlib import Path
import json
import struct
import sys

out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build")
build_id = "dma-start" if out.name == "build" else out.name
m6 = build_id.startswith(("m6-", "m7-", "m8-", "m9-", "m12-"))
slot = 0x3a740 if m6 else 0x9d740
if build_id in ("m12-flash-headroom-01", "m12-nor-dump-01", "m12-nor-dump-02", "m12-memory-01", "m12-sync-labels-01", "m12-dma-live-01", "m12-dma-live-02", "m12-dma-live-03", "m12-dma-live-04"):
    slot = 0x3b740
unified = build_id in ("m12-unified-01","m12-unified-02","m12-unified-03","m12-unified-04")
unified_version = 74 if build_id!="m12-unified-01" else 73
profile = {"m12-unified": "Legacy", "m12-modern": "Modern",
           "m12-hwdsp-legacy": "Legacy", "m12-hwdsp-modern": "Modern"}.get(build_id)
if profile:
    unified = True
    unified_version = 77 if profile == "Modern" else 76
start = 0x6000 if profile == "Modern" else 0x4000
if unified:
    slot = 0x41740 if profile == "Modern" else 0x43740
if profile:
    slot = 0x4d740 if profile == "Modern" else 0x4f740
manifest = json.loads((out / "manifest.json").read_text())
entry, = manifest["packages"]
header = Path("firmware/core/version.h").read_text()
release = header.split('#define COMPUTE_VERSION "')[1].split('"')[0]
if build_id.startswith("m12-hwdsp-"):
    release += ".hwdsp.1"
assert entry["model"] == "BlackBox"
assert entry["file"] == f"COMPUTE-{release}-{profile or build_id}-BlackBox.fwsc"
if profile:
    assert manifest["product"] == "COMPUTE" and manifest["version"] == release
    assert manifest["label"] == f"COMPUTE {release}" and entry["profile"] == profile
    assert entry["layout"] == "LIB6" and manifest["llfxAbi"] == "1.4"
else:
    assert manifest["label"] == f"COMPUTE {release} {build_id}"
    assert manifest["version"] == (unified_version if unified else 72 if m6 else 70)
raw = (out / entry["file"]).read_bytes()
assert len(raw) == entry["size"] and sha256(raw).hexdigest() == entry["sha256"]
markers = raw[47:960:48]
product = bytes(b - i - 1 for i, b in enumerate(markers) if b != 0x7d)
assert product == entry.get("protocolId", entry.get("product")).encode() == (f"BlackBox_9{unified_version}".encode() if unified else b"BlackBox_972" if m6 else b"BlackBox_970")
logical = b"".join(raw[i:i+47] for i in range(0, 960, 48)) + raw[960:]


def decode(data, key=0xffff):
    dest = bytearray(data)
    for i in range(len(dest)):
        dest[i] ^= key & 255
        key = ((key << 1) ^ (0x1021 if key & 0x8000 else 0)) & 0xffff
    return bytes(dest)


header = decode(logical[:64])
hcrc, tcrc, length, count = struct.unpack_from("<HHIH", header)
assert length == len(logical) and count == 2 and header[16:22] == b"AC791N"
assert crc_hqx(header[2:], 0) == hcrc and crc_hqx(logical[64:224], 0) == tcrc
payloads = {}
end = 0x400
for i in range(count):
    rec = decode(logical[64+80*i:144+80*i])
    kind, index, crc, _, off, length, aligned = struct.unpack_from("<HHHHIII", rec)
    assert index == i and off >= end and off % 256 == 0 and aligned == (length + 31) & ~31
    end = off + length
    data = logical[off:end]
    assert len(data) == length and crc_hqx(data, 0) == crc
    payloads[kind, rec[64:].rstrip(b'\0')] = data

assert payloads[100, b"ota.bin"] == (out / "ota.bin").read_bytes()
flash = payloads[0, b"flash.bin"]
assert len(flash) == (0x54000 if profile else 0x48000 if unified else 0x40000 if m6 else 0xa3000)
app = (out / f"COMPUTE-{release}.bin").read_bytes()
assert f"COMPUTE {release}".encode() in app and b"OP-PRODUCT:" + product in app
if profile:
    commit = manifest["build"]
    assert f"COMPUTE|{release}|{profile}|LIB6|1.4|{commit}\0".encode() in app
    assert f"{release} {commit}\0".encode() in app
else:
    assert build_id.encode() + b"\0" in app
area = flash[start:]
plain = b"".join(decode(area[i:i+32], 0x980f ^ (i >> 2)) for i in range(0, len(area), 32))
assert plain[0x120:0x120+len(app)] == app
assert plain[0x120+len(app):0x120+slot] == b'\xff' * (slot-len(app))
assert crc_hqx(plain[2:32], 0) == int.from_bytes(plain[:2], "little")
print("PASS: manifest, identity, UFW CRCs, app bytes/slot, embedded RAM loader")

if m6:
    def descriptor(offset):
        head = plain[offset:offset+32]
        assert crc_hqx(head[2:], 0) == int.from_bytes(head[:2], "little")
        return struct.unpack_from("<HII", head, 2)

    area_crc, entry_addr, area_size = descriptor(0)
    assert entry_addr == 0x2000120 and crc_hqx(plain[32:area_size], 0) == area_crc
    assert descriptor(32)[1:] == (0x120, slot)
    assert descriptor(64)[1:] == (0x120 + slot, area_size - 0x120 - slot)
    for offset, expected_name in [(32, b"app.bin"), (64, b"cfg_tool.bin")]:
        crc, pos, size = descriptor(offset)
        assert plain[offset+16:].startswith(expected_name + b"\0") and pos+size <= area_size
        assert crc_hqx(plain[pos:pos+size], 0) == crc
    cfg_crc, start, size = descriptor(area_size)
    assert start == 32 and start + area_size + size <= (0x54000 if profile else 0x48000 if unified else 0x40000)
    assert crc_hqx(plain[area_size+32:area_size+size], 0) == cfg_crc
    assert [descriptor(i)[1:] for i in range(96, 224, 32)] == [
        (0xa3000, 0x1b000), (0, 0xa3000), (0xbe000, 4096), (0xbf000, 0x40000)]
    print("PASS: M6 app, config, JLFS directory CRC domains and protected partitions")
