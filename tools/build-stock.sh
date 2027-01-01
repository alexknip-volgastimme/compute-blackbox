#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")/.."
tc=${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}
version=1
flags=
opt=-Os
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
case "${1:-}" in
    layout|layout-modern|layout-factory)
        version=2
        b=build/$1
        flags="-DCOMPUTE_SERVICE_V3=1 -DCOMPUTE_SERVICE_V4=1 -DCOMPUTE_LAYOUT=1"
        if [ "$1" != layout ]; then flags="$flags -DCOMPUTE_MODERN=1"; fi
        if [ "$1" = layout-factory ]; then flags="$flags -DFROM_V20=1"; fi ;;
    unified|factory|rollback)
        version=2
        b=build/$1
        flags=-DCOMPUTE_SERVICE_V3=1
        if [ "$1" != rollback ]; then backup=1; fi
        if [ "$1" = factory ]; then flags="$flags -DFROM_V20=1"; fi ;;
esac
if [ "${2:-}" = modern ]; then
    case "$1" in factory|rollback|unified) ;; *) exit 2 ;; esac
    flags="$flags -DCOMPUTE_SERVICE_V4=1 -DCOMPUTE_MODERN=1"
elif [ "${2:-}" = v4 ]; then
    flags="$flags -DCOMPUTE_SERVICE_V4=1"
fi
if [ "${3:-}" = lib5 ]; then
    case "$1" in factory|rollback|unified) ;; *) exit 2 ;; esac
    flags="$flags -DCOMPUTE_SERVICE_LIB5=1"
    b="$b-lib5-${2:-legacy}"
fi
case "${3:-}" in
    factory6|factory014)
        test "$1:$2" = factory:modern
        flags="$flags -DCOMPUTE_SERVICE_LIB6=1"
        opt=-Oz
        if [ "$3" = factory6 ]; then flags="$flags -DFACTORY_015=1"; fi
        b="$b-$3-modern" ;;
    up6|down6|stock6)
        case "$1:$3" in unified:up6|unified:down6|rollback:stock6) ;; *) exit 2 ;; esac
        case "$2" in v4|modern) ;; *) exit 2 ;; esac
        flags="$flags -DCOMPUTE_SERVICE_LIB6=1"
        if [ "$3" != up6 ]; then flags="$flags -DFROM_LIB6=1"; fi
        b="$b-$3-$2" ;;
esac
mkdir -p "$b"
cc="$tc/pi32v2/bin/clang"
"$cc" -target pi32v2 $flags -DCOMPUTE_STOCK="$version" -DCOMPUTE_BACKUP="$backup" -c firmware/loader/crt0_ldr.S -o "$b/start.o"
"$cc" -target pi32v2 $flags "$opt" -ffunction-sections -fno-builtin -Wall -Wno-unused-function \
    -DCOMPUTE_M6=1 -DCOMPUTE_STOCK="$version" -DCOMPUTE_BACKUP="$backup" -Ifirmware/hardware/bsp -c firmware/loader/loader.c -o "$b/service.o"
"$tc/pi32v2/bin/ld" --gc-sections -e _start -T firmware/loader/loader.ld "$b/start.o" "$b/service.o" -o "$b/service.elf"
"$tc/common/bin/objcopy" -O binary -j .text "$b/service.elf" "$b/service.bin"
PYTHONPATH=tools python3 -c 'import sys
from pathlib import Path
from mkloader import wrap
b=Path(sys.argv[1])
(b/"stock-020.bin").write_bytes(wrap((b/"service.bin").read_bytes(), mark=b"FELUCCA-LOADER-1" if b.name.startswith("layout") or b.name.split("-")[0] in ("unified","factory","rollback") else b"COMPUTE-STOCK-20"))' "$b"
test "$(wc -c < "$b/stock-020.bin")" -le 12288
if [ "${1:-}" = factory ] || [ "${1:-}" = layout-factory ]; then
    # Leave room for the pin and restart record in factory OTA staging.
    size=$(wc -c < "$b/stock-020.bin")
    test "$size" -gt 8192 && test "$size" -le 11520
fi
sha256sum "$b/stock-020.bin"
