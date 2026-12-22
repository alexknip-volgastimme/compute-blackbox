"""Losslessly pack the Optimist replay for the smaller Modern XIP slot."""
# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import re


def pack(data):
    # Literal runs (1..128) or a two-byte match (11-bit distance, 4-bit length).
    encoded = bytearray()
    literals = bytearray()

    def flush():
        if literals:
            encoded.append(len(literals) - 1)
            encoded.extend(literals)
            literals.clear()

    i = 0
    while i < len(data):
        for size in range(min(18, len(data) - i), 2, -1):
            pos = data.rfind(data[i:i + size], max(0, i - 2048), i + size - 1)
            if pos >= 0:
                flush()
                distance = i - pos - 1
                encoded.extend([128 | (size - 3) << 3 | distance >> 8, distance & 255])
                i += size
                break
        else:
            literals.append(data[i])
            if len(literals) == 128:
                flush()
            i += 1
    flush()
    return encoded


if __name__ == "__main__":
    source = Path("third_party/optimist-ble/hal/ble_rf_tables_v15.h").read_text()
    table = source.split("ble_rf_prog[", 1)[1].split("};", 1)[0]
    data = bytes(int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", table))
    assert len(data) == int(table.split("]")[0])
    encoded = pack(data)
    print("static const uint8_t packed_rf[] = {")
    for pos in range(0, len(encoded), 24):
        print("    " + ",".join(map(str, encoded[pos:pos + 24])) + ",")
    print("};")
