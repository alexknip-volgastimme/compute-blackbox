#!/bin/sh
set -eu
d=build/recall
mkdir -p "$d"
python3 tools/gains.py > "$d/gains.inc"
python3 tools/usb_filter.py > "$d/usb_coeff.inc"
cc=${CC:-clang}
flags="-std=c11 -O1 -g -Isdk/llfx -DLLFX_SAMPLE_RATE=48000 ${SANITIZE:-}"
twin() {
    "$cc" $flags -DLLFX_HEADROOM=1 -Dllfx_process="$1" -DLLFX_SNAPSHOT_BYTES="${3:-16}" -c "modules/pedal-effects/$2.c" -o "$d/$1.o"
}
twin hard hard-gate
twin fet fet-comp
twin fuzz harmonik-fuzz/harmonik-fuzz
twin quad quadramaschine/quadramaschine
twin pitsch pitschmaschine/pitschmaschine 32
twin jvm jvm-od1
twin cabinet_fx cabinet/cabinet
"$cc" $flags -DCOMPUTE_M3=1 -DCOMPUTE_M4=1 -DCOMPUTE_M5=1 -DCOMPUTE_M6=1 -DCOMPUTE_M7=1 \
    -DCOMPUTE_WET=1 -DCOMPUTE_ADAPTIVE=1 -DFX_SPL2=1 -Itests/usb-model -Itests -Ifirmware/audio -Ifirmware/usb -I"$d" \
    firmware/audio/mode.c firmware/audio/raw.c firmware/audio/gate.c firmware/audio/tuner.c firmware/audio/effect_route.c \
    firmware/usb/asrc.c docs/evidence/084-dma/stress.c "$d"/*.o -lm -o "$d/stress"
p=web/modules/pedal-effects-v1
exec "$d/stress" "$1" "$2" "$p/HARD-GATE.llfx" "$p/fet-comp.llfx" "$p/harmonik-fuzz.llfx" "$p/quadramaschine.llfx" \
    "$p/pitschmaschine.llfx" "$p/JVM-AMP-v5.llfx" "$p/CABINET.llfx" "${3:-600}"
