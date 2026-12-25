# TRANSPOSE v2 measurements

[Controls, timing and main results](../../../modules/pedal-effects/TRANSPOSE.md) · [v1 LLFX](../../../archive/llfx/transpose/transpose-v1.llfx) · [v2 LLFX](../../../web/modules/pedal-effects-v1/transpose.llfx)

## Host replay

Run from the repository root with Git object `2784de80803e630cc78d6ebf8614ff7e31a4a05e` available for v1. Use the [Guitar-TECHS loops and attribution](https://github.com/alexknip-volgastimme/pitschmaschine/blob/049b8bbcae5870d5dd74d0b66f0f1b72eda1bdb8/assets/loops/ATTRIBUTION.md) at that linked Pitschmaschine revision. The source chug.wav SHA-256 is `dc070d2ddad9daa3c0f19cda2e184bcd08c620e769bcead8d719dc45a92a255b`. This run used Clang 19, NumPy 2.3.5 and SciPy 1.17.0.

```sh
make transpose-test
OPENBLAS_NUM_THREADS=1 python3 docs/evidence/transpose-v2/replay.py /path/to/pitschmaschine/assets/loops
```

[replay.py](replay.py) compiles [probe.c](probe.c) twice and writes the host tables and the model input under `build/transpose-v2/`. Mono 44.1 kHz DI goes through polyphase resampling (160/147), −18 dBFS RMS normalization per loop, 24-bit scaling and 8-frame processing. Use MIX 100, DETUNE 0, VOLUME 0 dB and ATTACK 0 for timing. Additional ATTACK 50 and 100 rows show the effect of pick recovery. RAW is detached on the host. The C tests separately exercise an attached RAW stream with muted slot audio.

### Timing and attacks

* [di.csv](di.csv) forks the complete DSP state every 20 ms from 100 ms to 80 ms before the end. Measure the first absolute stereo-left difference above 0.02 FS between continuing the original and switching to silence. An 80 ms entry means no crossing in the window. We include these entries in all-point statistics and count them separately. No chug fork timed out. On chords 35–37 of 247 GUITAR forks timed out for −1…−7. [active.csv](active.csv) repeats the comparison on the same grid restricted to input peaks above 0.04 FS in the following 5 ms, including 166 chord positions. There were no GUITAR timeouts on this subset at −1…−7.
* Independently, compare the 4 ms RMS envelopes in 1 ms steps over 0–60 ms lag. Match isolated input rises to output rises within −2…60 ms. Rise detection uses a 4 ms difference, 0.06 FS height and 0.045 FS prominence with 30 ms peak spacing. For −1…−7 across five loops, 609 input events yielded 85 unmatched and 119 extra output rises in v1 vs 73 and 105 in GUITAR. On chug alone GUITAR missed more of the 91 rises (8 vs 1), with 25 vs 27 extras. This detector also reacts to changes in the sustain.
* [strikes.csv](strikes.csv) uses 40 synthetic decaying plucks at 75 ms spacing with 0/10/15/20/30 ms gaps and −1/−2/−5/−7/−12 st. After 100 ms silence the first pluck crossed 0.001 FS in 3–6 frames at ATTACK 0 and immediately at 50/100. For the other 39 plucks, count trailing 8 ms RMS rises above 0.085 FS, rearming below 0.04. Each ATTACK setting yielded 205 misses and 3 extras in 975 repeats in v1 vs 41 and 0 in GUITAR. GUITAR misses by gap were 23/12/6/0/0 out of 195 each. Without a gap the GUITAR P90 across shifts ranged from 21.8 to 26.7 ms. After 30 ms it was 1 ms for every shift.
* [picks.csv](picks.csv) shows sensitivity to a centered 4 ms detector, including low-frequency cycles and early timestamps from the centered window. It counted **more** secondary peaks in GUITAR (78 vs 66 at ATTACK 0), especially for the octave drop. Neither detector identifies audible doubles reliably. Check close palm mutes, pick repeats and quiet tails by ear.

### Tuning and articulation

[tones.csv](tones.csv) uses 2 s, 0.18 FS sinusoids and a Hann window after the first 250 ms. Cents use the interpolated maximum of the padded FFT. Target level is relative to the source amplitude. Original and strongest other bin outside ±8 bins (about ±1.46 Hz) are relative to the target projection. Residual is the energy after subtracting the fitted sinusoid relative to total energy. On drops through −12 st at the six test frequencies from B1 to 440 Hz, GUITAR original was at most −64.46 dBc, strongest spur −36.14 dBc and residual −43.03 dB. BASS original was at most −57.31 dBc including E1 and B0.

[chords.csv](chords.csv) measures the share of steady energy within ±2 Hz of expected fundamentals for equal-amplitude sine chords. Mean dB over the eight drops, v1 → GUITAR, was −0.854 → −0.001 for E5, −0.575 → −0.175 for open E and −0.638 → −0.039 for A. This test excludes pick noise and guitar overtones. [gestures.csv](gestures.csv) covers legato, a bend, vibrato and decay. The last 20 ms after release were silent. Replay checks BASS against v1 sample for sample on the DI loops and gestures, and checks upward GUITAR against v1 on the gestures.

### Design comparisons

The initial 640/800 variant reproduced chug medians of 14.5/16.1/16.0/14.9/16.3 ms at −1/−2/−5/−7/−12. Shrinking just the grain to 512 left medians around 14–15 ms. A strong preference for recent material in the original search brought medians below 12 ms but produced pitch errors over 27 ct. The selected algorithm estimates a nonzero recurrence and uses it to move forward. Extending the coarse search to 1200 helped the E5 chord. A steeper overlap gave no clear advantage in exploratory runs. Two separated coarse windows and an earlier start spread the work over more frames than the three-window prototype. These were tuning experiments. The paired CSV files compare the final packages' source revisions.

## COMPUMULATOR strict

[Strict runs](strict.csv) use the same local `sh tools/build.sh m12-unified` Legacy 0.8.2-dma firmware and ELF, 360 MHz, 1500 ms warmup, 4800 silent frames and 24000 chug frames (mono PCM16). The historical v1 CSV used a different firmware and input. Hashes for this comparison follow.

| Input | SHA-256 |
|---|---|
| FWSC | `d8142e92222d87d5a2da78b9b3566915b74d0e92e68cd22cae34202a58468a42` |
| ELF | `792432e7f97f572142ed432c79dde79f567d5cec648007431ad4a1f604be6e3c` |
| DI PCM in report | `30db54c1f6426dd07638e2edf7a4d2f91c291c72ae05563fa37faaa293881b3f` |
| TRANSPOSE v1 | `80ca40d2ab0fb9de671ed4412a742add3149c9c03147f24be3d03c52554f93b5` |
| TRANSPOSE v2 | `dee16ca5d2d0511360d54185169fa2bc6fb62cf4341c9b18b302e72f2486ddc8` |

For each version/mode, shift −2/−5/−12 and request 8/minimal use `tools/compumulator.sh run --mode strict --firmware <fwsc> --input build/transpose-v2/input.wav --warmup-ms 1500 --mhz 360 --scenario <json> --out <dir>`. Set wire SHIFT to 12 plus signed semitones, ATTACK 50 and MODE 0/1 on v2. Require execution of each package, the complete enabled mask and zero missing packages. Use TRANSPOSE alone (solo), followed by NAM-DUAL A2-Lite at Input Gain 100 and CAB-IR Atlanta Short with CPU1 jobs and SPL binding required (nam), or followed by TOMMY OD, XTC AMP and CABINET at defaults (amp). CPU0 IRQ is measured duty, firmware CPU0 is the device counter and CPU1 is scheduled time. Chain bytes sum declared synchronous state and package sizes separately, excluding optional long IR state. Stack values are sampled.

The two extra live rows start on GUITAR at −2 st. CC21 maps to slot 0 parameter 5. Values 127/0 at frames 1500/5200 changed the slot budget key to 1686613009/944282385 at probes 4000/7400. Scenes bypassed the slot at frame 8000 and restored it at 18000. Stereo PCM matched the empty chain over frames 9800–16999 in both DMA settings and differed again after re-enable.

All 54 steady cases and both live runs held DMA8 throughout capture, with zero diagnostics, late, masked, overwritten or gap blocks and no new deadline, worker or DMA fault counts. Every NAM run, including v1, already showed three DMA6 faults, one overrun and one service overrun after warmup, with admission result 7. These counters did not increase during capture. Treat cold admission separately from steady playback.

| Chain | Mode | CPU0 IRQ duty % | Peak IRQ µs | Min slack µs |
|---|---|---:|---:|---:|
| Solo | v1 | 10.43–10.70 | 26.28 | 140.38 |
| Solo | GUITAR | 10.62–12.14 | 27.94 | 138.72 |
| Solo | BASS | 10.43–11.01 | 30.96 | 135.71 |
| NAM | v1 | 51.96–52.24 | 102.32 | 64.33 |
| NAM | GUITAR | 52.14–53.67 | 101.03 | 65.63 |
| NAM | BASS | 51.96–52.53 | 108.37 | 58.29 |
| Amp | v1 | 33.40–33.66 | 65.77 | 100.89 |
| Amp | GUITAR | 33.57–35.09 | 63.60 | 103.05 |
| Amp | BASS | 33.43–33.97 | 69.67 | 96.98 |

Each row spans both requests and all three pitches. The two live runs peaked at 36.80 µs with at least 128.82 µs slack. BASS and v1 output matched exactly in solo and amp captures. Through NAM, the maximum PCM difference was eight 24-bit counts and the largest difference RMS was −134.35 dBFS. The separate stock agent DSP comparison at DMA16 passed its unchanged resource limits (peak IRQ 41.90 → 41.62 µs). All results are host or model observations. Hardware timing, converter peaks and musical acceptance need a pedal.
