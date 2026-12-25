# Five AMP and DISTORTION pairs

Baseline [af967cb5](https://github.com/alexknip-volgastimme/compute-blackbox/commit/af967cb5ce29b8b2fe642a98dc760d87e22ef9e3).
Each pair shares the fitted nonlinear core in `modules/pedal-effects/*-core.h`.
Only the pedal translation unit defines `DISTORTION`. It supplies the gain
law, boost transfer and calibrated tap to [distortion.h](../../../modules/pedal-effects/distortion.h).
The AMP translation unit owns the amp EQ, head voicing and output level.
[drive-common.h](../../../modules/pedal-effects/drive-common.h) shares the
one-pole integrator, round knee, bell and control comparison. PV52 and XTC
also share [relative EQ](../../../modules/pedal-effects/amp-relative.h).
All ten entries are synchronous CPU0 LLFX with the original 48 kHz ABI.
DRV is the SDK tag for Drive on the FX button. The RECTO pedal LCD label
is RECTO DIST to leave room for the category tag.

## Measurements

[Raw strict results](strict.csv) cover 116 captures on the same Legacy
0.8.3-fix build, COMPUMULATOR strict at 360 MHz, FIXED DMA8, 48 kHz.
Each capture follows a 1500 ms warmup, with a 2,100,000-count impulse
at frame 128 and the first 6144 frames of the SDK chord at frame 640.
This is a warm audio IRQ measurement. It does not characterize cold loading
on hardware. CPU is the increase in IRQ duty in percentage points over
the empty chain (3.38271%). The first column uses defaults, the second
sets Bass/Middle/Treble to 75/25/80. Peak is the largest absolute IRQ in
any single-module capture, including edits. The CSV also records factory
peaks. SRAM counts one image and one instance, separately rounded to 16 B
as in [the loader](../../../firmware/core/m7_presets.h). It excludes
firmware reservations and stack. Delay shows the declared algorithmic
frames and the first response at the codec including DMA (1024-count
threshold, empty 16 frames). Neither changed for any existing package.

| Module and version | CPU default | CPU EQ | Peak µs | LLFX B | State B | SRAM B | Delay / onset |
|---|---:|---:|---:|---:|---:|---:|---:|
| JVM AMP 4→5 | 11.03→10.66 | 11.03→10.66 | 29.07→27.55 | 4148→3808 | 236→228 | 4400→4048 | 3 / 18 |
| JVM DISTORTION 3→4 | 12.97→9.46 | 12.97→9.48 | 33.03→25.60 | 5046→4186 | 444→216 | 5504→4416 | 3 / 17 |
| PV52 AMP 5→6 | 10.62→10.42 | 11.86→11.66 | 37.94→30.59 | 4804→4482 | 256→256 | 5072→4752 | 3 / 16 |
| PV52 DISTORTION 1→2 | 10.92→10.53 | 10.91→10.53 | 29.69→28.81 | 5238→4846 | 484→256 | 5744→5104 | 3 / 17 |
| XTC AMP 3→4 | 9.94→9.76 | 9.94→9.76 | 27.34→27.03 | 3944→3510 | 216→216 | 4176→3744 | 4 / 19 |
| XTC DISTORTION 1 | 9.73 | 9.77 | 34.21 | 4028 | 232 | 4272 | 4 / 19 |
| CRUNCH 88 AMP 2→3 | 9.73→9.56 | 9.73→9.56 | 34.19→29.12 | 4860→4582 | 268→268 | 5136→4864 | 7 / 21 |
| X88 DISTORTION 1 | 8.23 | 8.23 | 25.75 | 4608 | 240 | 4848 | 3 / 18 |
| RECTO AMP 2→3 | 10.95→10.85 | 10.96→10.85 | 32.66→32.47 | 4792→4356 | 312→312 | 5120→4688 | 3 / 16 |
| RECTO DISTORTION 1 | 9.49 | 9.49 | 31.48 | 4200 | 264 | 4480 | 3 / 16 |

The seven updates save 3062 package bytes and 3536 B in the sum of
single-instance SRAM budgets. PV52 AMP skips neutral EQ. Its pedal costs
0.11 points more at defaults and 1.13 less with EQ. XTC is effectively
tied at steady settings and its pedal has a higher edit peak. Keeping
the histories warm avoids cold filter transitions. A size-first test of
the split RECTO code raised factory duty from 10.95 to 15.21 points in
an intermediate build. The shipped builds use speed optimization, compact
control loops and specialized unit-dry bells. JVM AMP shares the 96 kHz
pass out of line. Inlining it on the pedal saved about 0.65 points.

Scenarios include max Gain, max pedal Boost, all maxima, all minima with
output and Master left open, and MIDI sweeps to both stops and back.
Every scenario checked module execution, enabled masks, clock, DMA and
deadlines. Each pedal also drove its own AMP and CABINET. The largest
chain IRQ was 48.70 µs and the smallest slack was 117.96 µs. No lost,
late, masked or overwritten blocks and no converter clipping in these
captures. At maximum controls the internal headroom bus can exceed codec
full scale. Leave downstream attenuation for such presets.

All five AMPs match the prior PCM exactly in the 25 fixed-setting
comparisons. The whole-firmware MIDI WAVs differ during edits. The
scheduled USB events do not guarantee the same block of application.
Replaying the exact control snapshots at the same DMA8 boundaries in
the PI32 instruction model gives identical PCM from both packages and
the host implementation. Hardware timing and listening remain open.

## Pedal taps and level

- JVM uses the V7a/V8b tap after its 11-tap half-band decimator, before
  the tone stack and power stage. The last three drive stages stay at 96 kHz.
- PV52 retains the protected first knee, three ADAA averages, FIR and
  65 Hz tap coupling. It omits the fitted head response.
- XTC takes Blue after the 96 kHz three-stage cascade, 15-tap decimator,
  fitted coupling, mid cut and recovery, before the relative tone stack.
  Boost continuously interpolates the original frequency-dependent switch
  transfer. Gain 50 keeps the Blue reference.
- X88 takes the slow detector, coupling and final asymmetric polynomial
  after the two 96 kHz stages. It drops the four-frame capture alignment
  and five fixed head sections. Gain 60 selects the fifth calibrated anchor.
- RECTO retains four ADAA intervals, bright pot, charging, power-dependent
  tilt and phase, post coupling and symmetric FIR. It omits four fixed
  head sections and the adjustable Red stack. Gain 75 selects Original Thick.

The empirical models expose functional taps. They do not provide separately measured
physical preamps. Fixed volts per tap in JVM/PV52/XTC/X88/RECTO order
are 1.827, 1.612, 2, 6.93 and 2.46. The full SDK chord at −18 dBFS RMS
gives −19.710, −19.712, −19.705, −19.713 and −19.697 dBFS RMS at factory
settings. Peaks are −15.87, −14.46, −13.71, −13.31 and −13.73 dBFS.
Input and output volts use the 1.62 V peak Black Box scale. All pedals
use VOLUME 75, BOOST 0, EQ 50/50/50. Snapshot order stays unchanged.

## Loaded output network

[pedal-output.h](../../../modules/pedal-effects/pedal-output.h) uses the
unchanged MEGADRIVE calibration and trapezoidal network at 48 kHz after
decimation. It folds the two wiper shares and feedback impedances into
the node solve. Constant configuration is folded by JieLi. Only knob
changes update variable coefficients. Each pedal stores 108 B of tone
state including the Q 0.7, 800 Hz bell. IC1 rail correction still updates
both input nodes, the gyrator and feedback. The driver rails are referred
back through the level pot so VOLUME zero silences the stored DC as well.
PV52 v1 used a post-limiter level. With Gain, Boost and EQ at 100 and
Volume 75, PV52 v2 is 1.07 dB louder on the SDK chord. At factory settings
the change is +0.002 dB.

With simple rate scaling the worst magnitude error was 0.612 dB.
Setting the two-tap HF term to 0.61 times the 96 kHz coefficient gives
**0.383 dB maximum** over all 125 combinations of 0/25/50/75/100,
40–12000 Hz at 1 Hz spacing, using a 10 mV impulse at the EQ input.
The worst point is 12 kHz at 100/100/75. Bass peaks at +19.44 dB at
120 Hz and cuts −5.10 dB at 106 Hz. Middle is ±10 dB at 800 Hz.
Treble at 2/4/8 kHz is −5.35/−9.56/−12.25 and +5.51/+9.89/+13.02 dB.

At Gain, Boost and Volume 100 the JVM v3 chord hit neither rail with EQ
at noon. With all EQ at 100, IC1 and buffer hits were 21055 and 12717
out of 49152 samples. The new full-path residual relative to v3 was
−44.18 dB RMS in that case. Three 20 ms windows on attack, release and
quiet re-entry changed by at most 0.003 dB. At 4579, 7301 and 9479 Hz
with a 0.25 FS sine and max Gain/Boost, energy outside direct harmonic
bins relative to those bins measured −20.93/−14.60/−2.39 dB before and
−21.00/−14.76/−2.51 dB after. This is a folding proxy. The extreme
high-frequency stress tone still produces substantial aliasing.

## Reproduction and re-export

From the repository root with the pinned JieLi compiler, Clang, Cargo,
NumPy and SciPy available, use fresh output directories.

```sh
git worktree add --detach ../drive-base af967cb5ce29b8b2fe642a98dc760d87e22ef9e3
sh tools/build.sh m12-unified
CC=clang python3 tests/drive_family.py ../drive-base
python3 tests/drive_family_strict.py ../drive-base build/m12-unified/*.fwsc build/drive-check
python3 tools/import_drive_profiles.py ../drive-profiler
```

Use the importer with drive-profiler at
`69d74901f26ddd6b2a098efccdebd378e395b2eb`. The legacy exporters write
whole modules and must target scratch space. The importer runs them
there, checks the coefficient layouts and compares only fitted constants.
Use `--write` for an intentional calibration change, then rebuild both
members of each affected pair and repeat the tests. Keep LLFX identities,
UI, trims and versioning in COMPUTE. PV52 has a local calibration.
The multicapture exporter targets PV53.
