# TRANSPOSE v2

Pitch · 48 kHz · ABI 1.4 · ID `0x54524e53`. Put TRANSPOSE before NAM for direct pick response. GUITAR targets electric guitars through seven-string B1. Select **BASS** for four- or five-string bass including open B0. Both modes use the same upward shift.

| Page | Control | Range | Default | Byte |
|---|---|---|---|---|
| Main | SHIFT | −12 to +12 st | −2 st | 0 |
| Main | ATTACK | 0–100% | 50% | 1 |
| Main | VOLUME | −12 to +6 dB | 0 dB | 2 |
| MORE | MODE | GUITAR / BASS | GUITAR | 5 |
| MORE | MIX | 0–100% | 100% | 3 |
| MORE | DETUNE | −100 to +100 ct | 0 ct | 4 |

SETUP stays with the host. Presets, MIDI Learn and assignments keep the five original coordinates and ranges. Each numeric field stores the displayed value minus its minimum. MODE occupies bits 40–47. When a preset lacks MODE the host supplies the default GUITAR. For v1 pitch behavior choose BASS and save the preset. The [original v1 package](../../archive/llfx/transpose/transpose-v1.llfx) and [historical v1 evidence](../../docs/evidence/transpose-v1.csv) remain available.

DETUNE adjusts the single voice even at SHIFT 0. Try ±7 ct with MIX 50%. The ratio is `2^((SHIFT + DETUNE/100)/12)`. The wet signal is mono. Zero MIX or net unison passes both dry channels exactly at unity gain once controls settle. VOLUME trims the entire output. Edits ramp over 64 frames (1.33 ms). During a change of grain width the same heads hold phase and crossfade between tap spacings. Pending searches are cancelled. Reversing the edit retraces the fade.

ATTACK retains the v1 envelope and gain. RAW INPUT drives the fast and slow detector, with slot input as fallback. Only audio admitted to the slot feeds the 2.2 kHz high-pass filter, so RAW cannot bypass Smart Gate. A 3 ms decay and 30 ms retrigger guard limit pick restoration. ATTACK 0 disables it. The shifter always sees the full-band slot input.

## Timing and implementation

One 4096-frame history, one pair of heads and one search run synchronously on CPU0. No worker, heap, FFT, queued lookahead or minimum DMA request. State stays at 16,812 bytes. Package size falls from 10,900 to 9,746 bytes. The local scheduler leaves shared pitch code untouched.

* GUITAR drops use 512-frame grains. Every 256 frames of accumulated delay the incoming head can skip forward by a matching period or a power-of-two multiple that fits. When no period fits it continues the current read. This avoids the zero-lag match and keeps the splice from reaching back for an older note in steady operation.
* At the writer, two coarse comparisons spaced 160 frames apart cover lags 80…1200 in steps of eight. Comparable scores slightly favor a longer skip (about 0.3% maximum). Refine ±7 frames with 32 pairs. Eight pairs per audio frame finish in at most 342 frames with a 344-frame lead. Both heads keep the complementary v1 quartic window.
* BASS and all upward shifts retain the 1524-frame grain, 1600-frame search and up to 24 pairs per frame. BASS trades response time for low-frequency stability. GUITAR can leave B0 near the input pitch.
* A drop starts on the near tap after cold start or 4096 quiet frames. GUITAR can also restart on a rise to at least 0.001 FS after 10 ms below 1/8192 FS. Both tap positions including interpolation margin must lie inside that mute, the wet signal must have settled for 1 ms and the width transition must be complete. Otherwise the tail plays through.

The ABI has one static latency field. **576 frames (12 ms)** is a nominal estimate for the default guitar drop, based on the −2 st chug median. Delay varies with material, phase, pitch and MODE. Dry is immediate, the initial downshift tap is three frames away, and sustained BASS typically takes longer. Avoid relying on fixed sample alignment in parallel paths.

## Continuous response

Host C, 48 kHz, chug DI, 261 forks per row, ATTACK 0, MIX 100, DETUNE 0 and VOLUME 0 dB. Each cell gives v1 → v2 GUITAR in ms. A fork measures the first difference above 0.02 FS after replacing the future input with silence. It excludes converters, hardware buffering and perception.

| SHIFT | Median | P90 | Worst |
|---|---:|---:|---:|
| −1 | 29.56 → 10.15 | 44.44 → 16.42 | 51.21 → 22.56 |
| −2 | 32.83 → 11.63 | 43.96 → 19.42 | 51.50 → 27.04 |
| −3 | 32.52 → 11.08 | 44.38 → 19.17 | 55.19 → 28.67 |
| −4 | 31.29 → 11.75 | 43.04 → 19.46 | 52.52 → 26.10 |
| −5 | 32.90 → 11.46 | 44.13 → 19.58 | 52.83 → 28.02 |
| −6 | 33.38 → 11.90 | 45.13 → 19.10 | 54.81 → 27.00 |
| −7 | 32.83 → 11.58 | 44.48 → 18.79 | 53.81 → 26.81 |
| −12 | 32.94 → 11.71 | 45.35 → 18.69 | 57.85 → 25.46 |

For −1…−7, chug envelope correlation peaked at 10–14 ms vs 35–40 ms in v1. The full chord loop gave medians of 13.92–15.98 ms. Quiet sections prevented a P90 estimate within 80 ms. On active sections of all five loops the largest GUITAR P90 was 22.25 ms and the worst observation 30.31 ms, both on chords.

Single-tone downshift errors were within 0.60 ct from B1 through 440 Hz in GUITAR and 0.51 ct from B0 through 440 Hz in BASS. Synthetic open and power chords retained more energy around the shifted fundamentals than v1. Complex chords can still modulate. Repeated plucks improved overall, but some close attacks still merge or produce secondary envelope peaks. Upward shifts retain the v1 phase dependence and potential pick repeats. Trim before a narrow input or DAC. Peaks reached 1.64 FS in the DI tests with internal 8 FS headroom.

Run `make transpose-test` for the continuous response regression, control grid, RAW mute, short pauses, transition, onset and pitch checks. See [measurements and reproduction](../../docs/evidence/transpose-v2/README.md) for all loops, attack detectors, spectral results and [strict CPU and DMA runs](../../docs/evidence/transpose-v2/strict.csv). Physical timing, subjective attack and comparison with external pedals remain listening tests.
