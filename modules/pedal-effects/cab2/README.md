# CAB2 v1

Experimental CABINET v5 in its own 48 kHz native LLFX. ID `0x43414232`,
origin COMPUTE, category CAB. Install alongside [CABINET v4](../cabinet/README.md)
for A/B. Both modules accept the same eleven musical controls on screen.
The v4 module, its presets and bank remain independent.

## Using CAB2

CAB 1–8 follow the [original cabinet and mic list](../cabinet/README.md).
The first 48 models are the six close mics per cabinet in their original order.
Indices 48–49 are Hedgehog and Vox Rear. Storing Rear on any other original
cabinet falls back to Balanced until a compatible CAB is selected again.

| CAB | Models (zero-based) | Source folder | ROOM borrowed from |
|---|---|---|---|
| M1960 VINT | 50–52 | Marshall 1960 Vintage | SUHR V30 |
| M1960A | 53–55 | Marshall 1960A | SUHR GREEN |
| MOD CUSTOM | 56–58 | Modern Custom | HEDGE G1265 |

The new close mics have numbers 1, 2 and 3 in source order. There are no
stereo room measurements for these cabinets. The two 4×12 models reuse
the two closed Suhr rooms and Modern Custom uses the first 2×12 room.
ROOM defaults to zero. Like v4, a fade through silence isolates model changes.

The original fields keep byte offsets 0–10 and defaults. CAB extends to 10.
Two mutually exclusive fields have the same LCD label MIC and occupy the
same visible position. Byte 1 retains the original named mic. Byte 11
remembers the numbered mic independently. For automation of both sets,
assign the corresponding MIC on each. In COMPUMULATOR use `#1` or `#11`.

SHIFT moves the entire close-mic model by up to ±6 semitones. 50 is neutral.
AIR, THUMP and the eight stereo reflections retain their v4 tuning.
PRE-DELAY shifts the room taps by 0–10 ms. WIDTH controls stereo spread.
VOLUME defaults to 100. MODE and DRY MIX remain under MORE.

- CAB returns the stereo cabinet with optional direct L/R.
- LR MIX keeps the module's left input on the left.
- RECORDING keeps the raw left input on the left.
- The two split modes return a mono cabinet on the right, plus optional
  direct right input. DRY MIX at 100 adds unity direct independently of
  VOLUME. Check cancellation with Marshall mics before blending.

## Design

HP, LP and ten peaking sections use the v4 delta kernel. Only the active
model expands. A second-order all-pass uses the same loop with `t = -D`.
For a denominator `A = 1 + a1 z^-1 + (1-D) z^-2`, the result is
`1 - D(1-z^-2)/A`, which reverses its coefficients. It needs one more
coefficient triplet and two float states. The sign folds into the gain.
No block delay, worker, heap, FFT, FIR, per-sample trig or global mutable
state. Control updates retune one section per block, five SHIFT units
per sweep at most. A pending sweep finishes before a new target is used.

Each of the 12 words stores C in bits 0–10 and D in 11–20. Peaks store T
in 21–30 and its sign in bit 31. HP and LP derive T on load. The generator
checks all 100 spare fields in the original bank. CAB2 assigns HP 21–31 to
all-pass C, LP 21–30 to all-pass D and LP 31 to polarity. C code zero
disables the section. C and D retain the small positive binary float format
of v4 for low-frequency precision. Twelve words plus a float trim cost 52 B.

## Reproduction

The checked-in bank builds without external recordings. Run from the repository root
with the [standard tools](../../../docs/ENGINEERING.md#running-checks).

```sh
make CC=clang cabinet-test cab2-test
cmp build/modules/cab/CAB2.llfx web/modules/pedal-effects-v1/CAB2.llfx
python3 tests/cab2_parity.py
sh tools/build.sh m12-unified
python3 tests/cab2_strict.py "$(python3 tools/build_artifacts.py build/m12-unified)" build/cab2-strict-new
```

For offline refitting use the two original private archives and a private
calibration directory containing `DI-1.wav`, `DI-2.wav`, `DI-3.wav` and
`amp sample.wav` (96 kHz mono). Keep all WAVs and archives outside Git.
The recorded run used Python 3.12, NumPy 2.3.5, SciPy 1.17.0, GCC and one
BLAS thread per worker. The fitter writes the bank and CSVs to a separate
directory. Different numerical libraries or input recordings can change the fit.

```sh
OPENBLAS_NUM_THREADS=1 python3 modules/pedal-effects/cab2/fit.py \
    /path/to/8cabs.zip /path/to/+cabs.zip /path/to/calibration build/cab2-fit
cmp build/cab2-fit/bank.h modules/pedal-effects/cab2/bank.h
```

[Measured accuracy, resource usage and limitations](../../../docs/evidence/cab2/README.md)
