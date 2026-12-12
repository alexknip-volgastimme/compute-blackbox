#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")/.."
tc=${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}
cc=$tc/pi32v2/bin/clang
b=build/web-recovery
mkdir -p "$b"
for mode in CAPTURE RESTORE; do
    "$cc" -target pi32v2 -DRECOVERY_"$mode"=1 -c firmware/loader/crt0_ldr.S -o "$b/start.o"
    "$cc" -target pi32v2 -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function \
        -DCOMPUTE_M6=1 -DRECOVERY_"$mode"=1 -Ifirmware/hardware/bsp -c firmware/loader/loader.c -o "$b/$mode.o"
    "$tc/pi32v2/bin/ld" --gc-sections -e _start -T firmware/loader/loader.ld "$b/start.o" "$b/$mode.o" -o "$b/$mode.elf"
    "$tc/common/bin/objcopy" -O binary -j .text "$b/$mode.elf" "$b/$mode.bin"
    python3 tools/mkloader.py "$b/$mode.bin" "$b/$mode.ota"
done
PYTHONPATH=tools python3 - <<'PY'
import pxpkg, hashlib
from pathlib import Path
for mode in ['CAPTURE','RESTORE']:
    loader=Path('build/web-recovery',mode+'.ota').read_bytes()
    assert len(loader)<=0x4e00
    pkg=pxpkg.ufw(b'',loader,'BlackBox_972')
    image=b''.join(pkg[i:i+47] for i in range(0,960,48))+pkg[960:]
    # Stage only ota.bin. Never pass a vendor or application image to step 1.
    Path('build/web-recovery',mode+'.ufw').write_bytes(image)
    print(mode,hashlib.sha256(image).hexdigest())
PY
# Local preview of the existing installer, isolated from the published tree.
mkdir -p "$b/web/recovery"
cp "$b/"*.ufw "$b/web/recovery/"
if [ "${1:-}" = unified ]; then
    cp build/m12-unified-01/*.fwsc "$b/UNIFIED.fwsc"
    cp "$b/UNIFIED.fwsc" "$b/web/recovery/"
fi
cp web/*.js web/*.html web/*.css "$b/web/"
cp -R web/fonts "$b/web/"
