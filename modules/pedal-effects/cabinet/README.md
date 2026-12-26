# CABINET v5

48 kHz mono cabinet with stereo room reflections. Version 5 brings the phase-corrected
CAB2 models to CABINET's existing ID `0x4341424e`. Update CABINET in the library.
Its original eleven fields keep their saved offsets, defaults and assignment indices.
The CAB selector extends to eleven choices. The two new bytes initialize to zero.
Presets using CAB2's separate ID `0x43414232` still refer to CAB2. Replace that slot
manually to use CABINET v5.

| CAB | Close mic | Source |
|---|---|---|
| SUHR V30 | SM57 | Suhr V30 4×12 closed |
| SUHR GREEN | R-121 | Suhr G12M Greenback 4×12 closed |
| ORANGE 212V | SM57 | Orange PPC212V Neo Creamback 2×12 open, replaces Hedgehog |
| G12H ANNI | SM57 | G12H Anniversary 4×12 closed, replaces Vox |
| IOMMI 412 | SM57 | Tony Iommi TI412S 4×12 closed |
| HERITAGE112 | MD421 | G12M Heritage 1×12 open |
| BN10 410 | FET 47 | BN10-200X 4×10 |
| BN15 115 | FET 47 | BN15-400X 1×15 |
| M1960 VINT | 1–3 | Marshall 1960 Vintage |
| M1960A | 1–3 | Marshall 1960A |
| MOD CUSTOM | 1–3 | Modern Custom |

**MIC** selects Balanced, Bright, Dark, Dark 2, Fat or Thin for the first eight
cabinets. Orange also has Rear. A stored Rear selection on another cabinet
falls back to Balanced. The last three cabinets use numbered mics in source order.
The named and numbered selections occupy bytes 1 and 11. Only the applicable
MIC menu is visible. Assign MIDI independently for each set.

**SHIFT** transposes the fitted cabinet and its optional all-pass by up to
six semitones either way. 50 is neutral. Sweeps update one section per block.

**LOW CUT Hz** is a separate first-order high-pass on the wet signal after
AIR and THUMP, before the room feed. At 0 it is bypassed. From 5 to 250 Hz
in 5 Hz increments the extra attenuation is about 3 dB at the selected
frequency and approaches 6 dB/octave below it. SHIFT leaves this setting
alone. Byte 12 controls the cutoff. The DSP slews up to 5 Hz per block
and clears its single integrator when bypassed or changing models. The
filter uses g ≈ πf/Fs and b = g/(1+g). With y = x − b(x+2z) and z ← z+y,
the transfer function is (1−b)(1−z⁻¹)/(1−(1−2b)z⁻¹).

**ROOM** adds eight stereo reflections per cabinet. Orange and G12H use
their own TLM 107 room measurements. No rooms were supplied with the last
three cabinets. They share SUHR V30, SUHR GREEN and ORANGE 212V rooms
respectively. This also changes the room for MOD CUSTOM relative to CAB2.
PRE-DELAY adds 0–10 ms and WIDTH controls the stereo spread.

**MODE** and **DRY MIX** are under MORE. CAB returns a stereo cabinet with
optional direct left/right. LR MIX keeps the module's left input on the
left. RECORDING keeps the pedal's raw left input on the left. Both split
modes return a mono cabinet plus optional direct right input on the right.
DRY MIX at 100 adds unity direct independently of VOLUME and LOW CUT.

## Model and reproduction

The bank contains 58 models of 52 bytes and 384 bytes of room taps.
Models 0–47 are six mics per cabinet, 48 is Orange Rear and 49–57 are
the numbered mics. HP, LP and ten peaking sections use the v4 delta kernel.
An optional second-order all-pass shares the peak loop with t = −D. HP
bits 21–31 store its C code (zero skips it), LP bits 21–30 store D and
LP bit 31 stores the model polarity. LOW CUT uses no bank space. There is
no added block latency, heap or CPU1 worker.

Build and test from the repository root with the [standard tools](../../../docs/ENGINEERING.md#running-checks).

```sh
make CC=clang cabinet-test
cmp build/modules/cab/CABINET.llfx web/modules/pedal-effects-v1/CABINET.llfx
python3 tests/cabinet_parity.py
python3 tests/cabinet_browser.py
sh tools/build.sh m12-unified
fw=$(python3 tools/build_artifacts.py build/m12-unified)
python3 tests/cabinet_upgrade.py "$fw" build/cabinet-upgrade
python3 tests/cabinet_strict.py "$fw" build/cabinet-strict
```

The checked-in coefficients build without the original recordings. Offline
refitting requires three private archives and a calibration directory with
DI-1.wav, DI-2.wav, DI-3.wav and amp sample.wav (96 kHz mono). The fitter
uses the archived v4 bank and fitting utilities for the original shared
profiles. Keep the recordings outside Git.

```sh
OPENBLAS_NUM_THREADS=1 python3 modules/pedal-effects/cabinet/fit.py \
    /path/to/8cabs.zip /path/to/+cabs.zip "/path/to/orange anniv.zip" \
    /path/to/calibration build/cabinet-fit
cmp build/cabinet-fit/bank.h modules/pedal-effects/cabinet/bank.h
```

[Measurements](../../../docs/evidence/cabinet-v5/README.md) · [Archived releases](../../../archive/llfx/cabinet/README.md)
