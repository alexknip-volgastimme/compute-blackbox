#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")/.."
tc=${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}
version=1
backup=0
b=build/stock
if [ "${1:-}" = backup ]; then
    version=2
    backup=1
    b=build/backup-usb
elif [ "${1:-}" = usb ]; then
    version=2
    b=build/stock-usb
fi
mkdir -p "$b"
cc="$tc/pi32v2/bin/clang"
"$cc" -target pi32v2 -DCOMPUTE_STOCK="$version" -DCOMPUTE_BACKUP="$backup" -c firmware/loader/crt0_ldr.S -o "$b/start.o"
"$cc" -target pi32v2 -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function \
    -DCOMPUTE_M6=1 -DCOMPUTE_STOCK="$version" -DCOMPUTE_BACKUP="$backup" -Ifirmware/hardware/bsp -c firmware/loader/loader.c -o "$b/service.o"
"$tc/pi32v2/bin/ld" --gc-sections -e _start -T firmware/loader/loader.ld "$b/start.o" "$b/service.o" -o "$b/service.elf"
"$tc/common/bin/objcopy" -O binary -j .text "$b/service.elf" "$b/service.bin"
PYTHONPATH=tools python3 -c 'import sys
from pathlib import Path
from mkloader import wrap
b=Path(sys.argv[1])
(b/"stock-020.bin").write_bytes(wrap((b/"service.bin").read_bytes(), mark=b"COMPUTE-STOCK-20"))' "$b"
test "$(wc -c < "$b/stock-020.bin")" -le 12288
sha256sum "$b/stock-020.bin"
