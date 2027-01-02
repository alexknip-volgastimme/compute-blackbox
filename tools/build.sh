#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tc=${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}
cc=$tc/pi32v2/bin/clang
ld=$tc/pi32v2/bin/ld
oc=$tc/common/bin/objcopy
od=$tc/common/bin/objdump
# Keep the normal image and every cold-start experiment in separate directories.
m3=0
m4=0
m5=0
m6=0
adaptive=0
wet=0
m7=0
ble=0
scale_trace=0
version=70
slot=0x9D740
package_flags=
release=$(sed -n 's/^#define COMPUTE_VERSION "\([^"]*\)"/\1/p' firmware/core/version.h)
test -n "$release"
m8_id=m8-dma-recover-01
m9_id=m12-headroom-01
events_id=m9-editor-events-01
colors_id=m12-llfx-colors-01
if [ "${1:-}" = m9-ble-dir ]; then echo "build/$m9_id"; exit 0; fi
if [ "${1:-}" = m9-editor-events-dir ]; then echo "build/$events_id"; exit 0; fi
if [ "${1:-}" = m12-llfx-colors-dir ]; then echo "build/$colors_id"; exit 0; fi
if [ "${1:-}" = m8-dir ]; then echo "build/$m8_id"; exit 0; fi
pair=0
case "${1:-}" in
    m12-pair) pair=1; set -- m12-unified ;;
    m12-hwdsp-pair) pair=1; set -- m12-hwdsp-legacy ;;
esac
expanded=0
modern=0
hardware_dsp=0
debug_diag=0
if [ "${1:-}" = m12-debug-modern ] || [ "${1:-}" = m12-debug-legacy ]; then
    test "$#" -eq 1
    debug_diag=1
    release=$release.debug
    if [ "$1" = m12-debug-modern ]; then set -- m12-modern; else set -- m12-unified; fi
fi
if [ "${1:-}" = m12-hwdsp-modern ] || [ "${1:-}" = m12-hwdsp-legacy ]; then
    test "$#" -eq 1
    hardware_dsp=1
    release=$release.hwdsp.1
    if [ "$1" = m12-hwdsp-modern ]; then set -- m12-modern; else set -- m12-unified; fi
fi
if [ "${1:-}" = m12-modern ]; then modern=1; set -- m12-unified; fi
if [ "${1:-}" = m12-unified ]; then expanded=1; set -- m12-dma-live; fi
# Separate, immutable preparation package. Same M12 application, only
# the existing read-only command 61 is enabled. Stock code stays in RAM.
dump_id=m12-nor-dump-01
if [ "${1:-}" = m12-restore ]; then
    test "$#" -eq 1
    dump_id=m12-nor-dump-02
    set -- m12-nor-dump
fi
case "${1:-default}" in
    default) test "$#" -le 1; b=build; id=dma-start; bench=0; trace=0; boot=0 ;;
    adaptive|wet|m6|m8|m9-ble|m9-editor-events|m12-llfx-colors|m12-sequence-editor|m12-ble-storage|m12-sequence-live|m12-para-edit|m12-qm-opt|m12-dma-admission|m12-tuner-bass|m12-llfx-release|m12-bypass|m12-master-range|m12-battery-adc|m12-live-edit|m12-dma-policy|m12-bypass-state|m12-fx-controls|m12-replace|m12-keep-state|m12-adaptive-recovery|m12-flash-headroom|m12-nor-dump|m12-memory|m12-sync-labels|m12-dma-live)
        test "$#" -eq 1
        id=m6-store-02; b=build/$id; bench=1; trace=0; boot=5; m3=1; m4=1; m5=1; m6=1
        if [ "$1" = adaptive ]; then adaptive=1; id=m6-chain-01; b=build/$id; bench=0; fi
        if [ "$1" = wet ]; then adaptive=1; wet=1; id=m6-usb-01; b=build/$id; bench=0; fi
        if [ "$1" = m8 ]; then adaptive=1; wet=1; m7=1; id=$m8_id; b=build/$id; bench=0; fi
        if [ "$1" = m9-ble ] || [ "$1" = m9-editor-events ] || [ "$1" = m12-llfx-colors ] || [ "$1" = m12-sequence-editor ] || [ "$1" = m12-ble-storage ] || [ "$1" = m12-sequence-live ] || [ "$1" = m12-para-edit ] || [ "$1" = m12-qm-opt ] || [ "$1" = m12-dma-admission ] || [ "$1" = m12-tuner-bass ] || [ "$1" = m12-llfx-release ] || [ "$1" = m12-bypass ] || [ "$1" = m12-master-range ] || [ "$1" = m12-battery-adc ] || [ "$1" = m12-live-edit ] || [ "$1" = m12-dma-policy ] || [ "$1" = m12-bypass-state ] || [ "$1" = m12-fx-controls ] || [ "$1" = m12-replace ] || [ "$1" = m12-keep-state ] || [ "$1" = m12-adaptive-recovery ] || [ "$1" = m12-flash-headroom ] || [ "$1" = m12-nor-dump ] || [ "$1" = m12-memory ] || [ "$1" = m12-sync-labels ] || [ "$1" = m12-dma-live ]; then
            adaptive=1; wet=1; m7=1; ble=1; scale_trace=1; bench=0
            id=$m9_id
            if [ "$1" = m9-editor-events ]; then id=$events_id; fi
            if [ "$1" = m12-llfx-colors ]; then id=$colors_id; fi
            if [ "$1" = m12-sequence-editor ]; then id=m12-sequence-editor-01; fi
            if [ "$1" = m12-ble-storage ]; then id=m12-ble-storage-01; fi
            if [ "$1" = m12-sequence-live ]; then id=m12-sequence-live-01; fi
            if [ "$1" = m12-para-edit ]; then id=m12-para-edit-01; fi
            if [ "$1" = m12-qm-opt ]; then id=m12-qm-opt-01; fi
            if [ "$1" = m12-dma-admission ]; then id=m12-dma-admission-02; fi
            if [ "$1" = m12-tuner-bass ]; then id=m12-tuner-bass-01; fi
            if [ "$1" = m12-llfx-release ]; then id=m12-llfx-release-01; fi
            if [ "$1" = m12-bypass ]; then id=m12-bypass-01; fi
            if [ "$1" = m12-master-range ]; then id=m12-master-range-01; fi
            if [ "$1" = m12-battery-adc ]; then id=m12-battery-adc-01; fi
            if [ "$1" = m12-live-edit ]; then id=m12-live-edit-01; fi
            if [ "$1" = m12-dma-policy ]; then id=m12-dma-policy-02; fi
            if [ "$1" = m12-adaptive-recovery ]; then id=m12-adaptive-recovery-01; fi
            if [ "$1" = m12-keep-state ]; then id=m12-keep-state-01; fi
            if [ "$1" = m12-replace ]; then id=m12-replace-01; fi
            if [ "$1" = m12-fx-controls ]; then id=m12-fx-controls-01; fi
            if [ "$1" = m12-bypass-state ]; then id=m12-bypass-state-01; fi
            if [ "$1" = m12-flash-headroom ]; then id=m12-flash-headroom-01; fi
            if [ "$1" = m12-nor-dump ]; then id=$dump_id; fi
            if [ "$1" = m12-memory ] || [ "$1" = m12-sync-labels ]; then id=$1-01; fi
            if [ "$1" = m12-dma-live ]; then id=m12-dma-live-04; fi
            b=build/$id
        fi
        version=72; slot=0x3A740; package_flags=--m6
        if [ "$1" = m12-flash-headroom ] || [ "$1" = m12-nor-dump ] || [ "$1" = m12-memory ] || [ "$1" = m12-sync-labels ] || [ "$1" = m12-dma-live ]; then slot=0x3B740; fi ;;
    m5)
        test "$#" -le 2
        case "${2:-16}" in
            16) boot=5 ;; 32) boot=4 ;; 64) boot=3 ;; *) exit 2 ;;
        esac
        id=m5-dma${2:-16}-01; b=build/$id; bench=1; trace=0; m3=1; m4=1; m5=1 ;;
    m4)
        test "$#" -eq 1
        id=m4-route-02; b=build/$id; bench=1; trace=0; boot=5; m3=1; m4=1 ;;
    m3|m3-trace)
        id=m3-core-04; trace=0
        if [ "$1" = m3-trace ]; then id=m3-core-trace-04; trace=1; fi
        b=build/$id; bench=1; boot=5; m3=1 ;;
    perf|trace)
        case "${2:-}" in
            44100-64) boot=0 ;; 44100-32) boot=1 ;; 44100-16) boot=2 ;;
            48000-64) boot=3 ;; 48000-32) boot=4 ;; 48000-16) boot=5 ;;
            *) echo "Expected 44100 or 48000 and 64, 32 or 16 (e.g. 48000-16)" >&2; exit 2 ;;
        esac
        test "$#" -eq 2
        id=bench-$1-$2; b=build/$id; bench=1; trace=0
        if [ "$1" = trace ]; then trace=1; fi ;;
    *) echo "Expected default, perf, trace, m3, m3-trace, m4, m5, m6 or adaptive" >&2; exit 2 ;;
esac
if [ "$expanded" = 1 ]; then
    id=Legacy; b=build/m12-unified; version=76; slot=0x4F740
fi
modern_profile() {
    modern=1; id=Modern; b=build/m12-modern; version=77; slot=0x4D740
    if [ "$hardware_dsp" = 1 ]; then b=build/m12-hwdsp-modern; fi
}
if [ "$modern" = 1 ]; then
    modern_profile
elif [ "$hardware_dsp" = 1 ]; then
    b=build/m12-hwdsp-legacy
fi
if [ "$debug_diag" = 1 ]; then
    if [ "$modern" = 1 ]; then b=build/m12-debug-modern; else b=build/m12-debug-legacy; fi
elif [ "$expanded" = 1 ]; then
    scale_trace=0
fi
bsp=firmware/hardware/bsp
sdk=firmware/hardware/sdk
mkdir -p "$b"
build_id=$id
if [ "$expanded" = 1 ]; then
    # The embedded identity follows application inputs. Repackaging or
    # changing a standalone RAM service does not create a new application.
    # The firmware includes SDK headers. Changes to the host LLFX packer
    # and its documentation alone must not relabel an already built pair.
    build_id=$(git log -1 --format=%h --abbrev=12 -- firmware 'sdk/llfx/*.h' third_party tools/gains.py tools/hwdsp_sine.py tools/usb_filter.py ":(exclude)firmware/loader" 2>/dev/null || echo unknown)
fi
cat > "$b/build_id.h" <<EOF
#define BUILD_ID "$build_id"
#define COMPUTE_BENCH $bench
#define COMPUTE_TRACE $trace
#define BOOT_MODE $boot
EOF
python3 tools/gains.py > "$b/gains.inc"
if [ "$hardware_dsp" = 1 ]; then
    python3 tools/hwdsp_sine.py > "$b/hwdsp_sine.inc"
fi
dump=$expanded
if [ "${1:-}" = m12-nor-dump ]; then dump=1; fi
compile() {
    "$cc" -target pi32v2 -mcpu=r3 -mfprev1 -Os -ffunction-sections -fdata-sections \
        -fno-builtin -Wall -Werror=implicit-function-declaration -Wno-unused-function \
        -DCOMPUTE_HWDSP=$hardware_dsp "-DCOMPUTE_VERSION=\"$release\"" \
        -DCOMPUTE_DUAL=$expanded -DCOMPUTE_MODERN=0 -DCOMPUTE_LIB6=$expanded -DCOMPUTE_UNIFIED=$expanded -DCOMPUTE_NOR_DUMP=$dump -DCOMPUTE_SCALE_TRACE=$scale_trace -DCOMPUTE_BLE=$ble -DCOMPUTE_M7=$m7 -DFM1_CPU1=$wet -DFM1_CPU1_RECORD=$m7 -DFM1_CPU1_FALLBACK=1 -DCOMPUTE_WET=$wet -DCOMPUTE_ADAPTIVE=$adaptive -DCOMPUTE_M3=$m3 -DCOMPUTE_M4=$m4 -DCOMPUTE_M5=$m5 -DCOMPUTE_M6=$m6 -Isdk/llfx -I"$bsp" -Ifirmware/hardware -Ifirmware/audio -Ifirmware/usb -I"$b" "$@"
}
for file in crt0 fm1_vec fm1_isr; do
    compile -c "$bsp/$file.S" -o "$b/$file.o"
done
# The LIB5 core and the vendor IIS bitcode share one optimisation pass.
# This lets Clang see the disabled SDK log tags and no-op print hooks.
# Keep the DMA, route, ASRC, BLE, startup and loader objects independent.
iis_obj=$b/iis.o
core_flags=
if [ "$expanded" = 1 ]; then
    # Use the r3 short hardware repeat for fixed-size copies in the LIB5
    # core. Keep the separately timed DSP/ASRC, radio and loader flags.
    core_flags="-Oz -mllvm -pi32v2-enable-rep-memop -Xclang -mlink-bitcode-file -Xclang $sdk/iis.bc"
    iis_obj=
else
    "$cc" -target pi32v2 -Os -c -x ir "$sdk/iis.bc" -o "$iis_obj"
fi
compile $core_flags -g -Xclang -fdebug-compilation-dir -Xclang . -c firmware/core/compute.c -o "$b/core.o"
compile -c firmware/audio/mode.c -o "$b/mode.o"
compile -c firmware/audio/raw.c -o "$b/raw.o"
service_obj=
if [ "$scale_trace" = 1 ]; then
    compile -S firmware/audio/raw.c -o "$b/raw.s"
    python3 tools/scale_probe.py "$b/raw.s" "$b/scale_probe.S"
    compile -c "$b/scale_probe.S" -o "$b/scale_probe.o"
    service_obj="$b/scale_probe.o"
fi
if [ "$m3" = 1 ]; then
    compile -c firmware/audio/gate.c -o "$b/gate.o"
    compile -Oz -c firmware/audio/tuner.c -o "$b/tuner.o"
    python3 tools/usb_filter.py > "$b/usb_coeff.inc"
    compile -c firmware/usb/asrc.c -o "$b/asrc.o"
    service_obj="$service_obj $b/asrc.o $b/gate.o $b/tuner.o"
fi
if [ "$m4" = 1 ]; then
    compile -c firmware/audio/effect_route.c -o "$b/effect_route.o"
    service_obj="$service_obj $b/effect_route.o"
fi
if [ "$wet" = 1 ]; then
    compile -c "$bsp/fm1_cpu1.S" -o "$b/cpu1.o"
    service_obj="$service_obj $b/cpu1.o"
fi
if [ "$ble" = 1 ]; then
    python3 firmware/ble/pack_rf.py > "$b/packed_rf.h"
    # Black Box M9 BLE profile: BB END can read zero with valid DMA bounds.
    compile -Oz -DBT_EXPERIMENT_ZERO_END=1 -DBT_EXPERIMENT_WIFI_DMA_OFF=1 -iquote firmware/ble -Ithird_party/optimist-ble/src -Ithird_party/optimist-ble/hal \
        -c firmware/ble/radio.c -o "$b/ble-radio.o"
    service_obj="$service_obj $b/ble-radio.o"
fi
app_limit=$slot
image_flags=
if [ "$expanded" = 1 ]; then app_limit=0x4D740; image_flags=--defsym=LIB6_IMAGE=1; fi
"$ld" --gc-sections -e _start --defsym=APP_SIZE=$app_limit --defsym=LIBRARY_POOL=$m6 $image_flags -T firmware/app.ld -Map "$b/compute.map" \
    "$b/crt0.o" "$b/fm1_vec.o" "$b/fm1_isr.o" "$b/core.o" "$b/raw.o" "$b/mode.o" $service_obj $iis_obj -o "$b/compute.elf"
for section in text ram_text data; do
    "$oc" -O binary -j ".$section" "$b/compute.elf" "$b/$section.bin"
done
cat "$b/text.bin" "$b/ram_text.bin" "$b/data.bin" > "$b/COMPUTE-$release.bin"
# Keep the loader, SPL, physical slot and FWSC specific to each board.
package_profile() {
    "$cc" -target pi32v2 -DCOMPUTE_MODERN=$modern -DCOMPUTE_LIB6=$expanded -DCOMPUTE_UNIFIED=$expanded -c firmware/loader/crt0_ldr.S -o "$b/loader-start.o"
    "$cc" -target pi32v2 -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function \
        -DCOMPUTE_MODERN=$modern -DCOMPUTE_LIB6=$expanded -DCOMPUTE_UNIFIED=$expanded -DCOMPUTE_M6=$m6 -include "$b/build_id.h" -I"$bsp" -c firmware/loader/loader.c -o "$b/loader.o"
    "$ld" --gc-sections -e _start -T firmware/loader/loader.ld "$b/loader-start.o" "$b/loader.o" -o "$b/loader.elf"
    "$oc" -O binary -j .text "$b/loader.elf" "$b/loader.bin"
    "$od" -h "$b/compute.elf" > "$b/app-sections.txt"
    "$od" -h "$b/loader.elf" > "$b/loader-sections.txt"
    python3 tools/check_layout.py "$b" "$slot" "$release"
    python3 tools/mkloader.py "$b/loader.bin" "$b/ota.bin"
    python3 tools/pxpkg.py "$b/COMPUTE-$release.bin" "$b/ota.bin" "$b" --version "$version" $package_flags --app-slot "$slot" --label "COMPUTE $release $id" --name "COMPUTE-$release-$id" --sdk-files "$sdk/packager"
}
package_profile
if [ "$pair" = 1 ]; then
    # Both use COMPUTE_DUAL and the smaller link limit. Keep the matching
    # ELF and map beside each package for historical tooling and diagnostics.
    shared=$b
    modern_profile
    mkdir -p "$b"
    for file in compute.elf compute.map build_id.h text.bin ram_text.bin data.bin "COMPUTE-$release.bin"; do
        cp "$shared/$file" "$b/$file"
    done
    package_profile
fi
