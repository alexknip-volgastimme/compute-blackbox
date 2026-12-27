# SCHIMVERB v2

The BLACKHOLE mode of SCHWARZLOCH inspired the slower second oscillator, deeper rotations, softer attack and quadratic decay curve. Two more stereo taps fill the gap before the long returns. SIZE makes better use of all four delay lines at medium settings. The unshifted field now sustains through the SOLA mix at intermediate SHIMMER values.

The [active LLFX](../../../web/modules/pedal-effects-v1/schimverb.llfx) uses 8,556 bytes, down from 8,690. It retains the v1 control layout, level law and 56,936-byte state. Existing presets will ring longer.

## Measurement

With factory settings and DRY muted, estimated low-mid RT60 went from 4.26 to 16.02 seconds. With SHIMMER off it went from 7.98 to 24.15 seconds. Energy in the 3–4 second window rose 26.58 dB at factory settings while the first half second changed by −0.12 dB. The host probe uses a stereo impulse, a 100–1000 Hz band and the −5 to −25 dB integrated energy slope. The v1 comparison below used a different probe.

COMPUMULATOR strict on Modern 0.9.4 at 360 MHz kept DMA8 in FIXED 8 and MINIMAL. With FIXED 8 the factory module used 13.73% CPU0 IRQ and NAM DUAL → CAB IR Short (Atlanta) → SCHIMVERB used 57.73% with a peak IRQ of 110.64 µs. During parameter changes with MINIMAL the chain reached 114.85 µs. Minimum slack across all v2 runs was 51.81 µs. Physical timing and listening remain open.

The pitch probe uses NumPy. Run from the repository root with the pinned PI32 toolchain.

```sh
make build/modules/pedal-effects/schimverb.llfx
git show ba590de459edea997cc38083d532cdee12b7dca0:modules/pedal-effects/schimverb.c > build/schimverb-v1.c
git show ba590de459edea997cc38083d532cdee12b7dca0:web/modules/pedal-effects-v1/schimverb.llfx > build/schimverb-v1.llfx
python3 tests/schimverb.py build/modules/pedal-effects/schimverb.llfx build/schimverb-v1.c
python3 docs/evidence/schimverb/pitch.py
git worktree add --detach build/modern-094 e15353f4ad168d370a4fe8ad5308678067920be7
(cd build/modern-094 && sh tools/build.sh m12-modern)
python3 docs/evidence/schimverb/strict.py build/modern-094/build/m12-modern/*.fwsc build/schimverb-v1.llfx build/modules/pedal-effects/schimverb.llfx
```

# SCHIMVERB v1 internal comparison

Base `12a862f11ba9`, Modern 0.9.4 build `e15353f4ad16`, firmware SHA-256 `7cf35492a0d4e6484defe135a54b9bb5fd6fcd6a9b3c3ca6521060bb8718076b`. Both files use COMPUTE REV ID `0x53435642`, version 1, ABI 1.5, identical controls, UI and 16-byte snapshots. Load one at a time. Version 1 shipped the SOLA build. To reproduce this historical comparison use commit `ba590de459ed`. F3 remains an internal comparison build.

The default build keeps SOLA on the normalized sum. The experimental `SCHIMVERB_F3` build redirects the two moving heads to the longest line and replaces only its feedback coordinate. It matches rising zero crossings at head restarts. Two reads per head per 24 kHz tick allow filtering before decimation. No extra pitch history or correlation search. At zero pitch or depth the pitch path stops after fading out (up to 8 ms for F3, about 96 ms for SOLA). The original decay curve is shared, including the feedback cap at small SIZE. At SIZE 0 the last 19 DECAY settings saturate.

## Results

The F3 build saves 5,428 bytes of state and 2,700 bytes of resident image. The complete NAM DUAL → CAB IR Short (Atlanta) → effect chain uses 140,716 bytes of declared state and 30,562 bytes of loaded images for F3 versus 146,144 and 33,262 for SOLA. These exclude shared engine workspace. See strict.csv for measured IRQ duty, scheduled CPU1 time and peak/slack over the 12,000-frame probe after 1500 ms warmup. Both FIXED 8 and MINIMAL ran at DMA8. No missed jobs or audio gaps in either candidate. Legacy SHIMMER ran alone. Its three-slot chain stayed disabled in both modes and is excluded. No physical measurements.

At 15 frequencies and all 24 nonzero intervals, absolute pitch error (median / p95 / max, cents) was 0.33 / 1.27 / 8.76 for SOLA and 0.41 / 1.14 / 3.30 for F3. Plain crossfading in F3 without phase alignment gave 20.71 cents median. For a 440 Hz burst at −12, the first shifted band held −6.4 dB of total windowed tail energy with SOLA and −15.8 dB with F3. At +12 on 220 Hz the corresponding readings were −8.6 and −14.1 dB. Higher shifted bands remained present. The F3 return favors different harmonics. The effect of this change on playing needs listening on hardware.

Band-limited RT60 estimates (100–1000 Hz, integrated stereo energy from −5 to −25 dB) at SIZE 65, TONE 50, zero pre-delay and otherwise default settings were 4.34 s for SOLA and 3.91 s for F3. With SHIMMER off both measured 8.10 s at DECAY 60 and 32.93 s at DECAY 100. In 50 maximum-decay tests per build, the worst late energy change was −22.09 dB (11–12 s vs 0.2–1.2 s). The strict default solo PCM matched host PCM sample for sample after the recorded slot budget plus one DMA8 slice of warmup, a 16-frame transport offset and the firmware master gain of 0.25.

## Reproduction

Run at repository root with the pinned PI32 toolchain. The pitch check needs NumPy. The strict comparison uses the matching Modern ELF.

```sh
python3 docs/evidence/schimverb/build.py
python3 docs/evidence/schimverb/pitch.py
for variant in sola f3; do
    flags=
    if test "$variant" = f3; then flags=-DSCHIMVERB_F3; fi
    cc -O2 -ffp-contract=off -std=c11 -Imodules/pedal-effects -Isdk/llfx \
        -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 $flags \
        docs/evidence/schimverb/check.c -lm -o build/schimverb/$variant/check
    build/schimverb/$variant/check
done
python3 docs/evidence/schimverb/strict.py build/m12-modern/COMPUTE-0.9.4-Modern-BlackBox.fwsc
```
