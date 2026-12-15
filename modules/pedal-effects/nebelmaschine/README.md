# NEBELMASCHINE

NEBELMASCHINE turns a rolling mono recording into a stereo cloud of up to 48 overlapping grains. Every grain has its own duration, read position, direction, glide and pan.

Choose **Reverb → NEBELMASCHINE** in the editor library or press **REV** on the pedal. Version 15 reduces the cost of dense clouds and keeps existing snapshots, assignments and micro presets compatible. [Editor library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [LLFX package](../../../web/modules/pedal-effects-v1/nebelmaschine.llfx)

Version 8 introduced the 32-byte LLFX snapshot and requires COMPUTE `m8-snapshot32-02` or later. Recreate NEBEL slots and settings when migrating from versions before v8.

## Controls

| LCD control | Action |
|---|---|
| GRAIN SIZE, SIZE VAR | Set nominal duration from 10 to 1000 ms and its per-grain variation from 0 to 100%. At 100%, each grain draws a duration from half to twice the nominal size before applying the history limit. |
| DENSITY, SHAPE | In FREE mode, aim for 1–48 simultaneous grains. The launch rate adapts to measured grain duration, including variation and trajectory clipping. Shape runs from a plucked attack through a smooth bell at 50 to a flat top with tapered edges at 100. A full pool skips the next launch. |
| PITCH, SPREAD, SCALE, REVERSE | Transpose by −24 to +24 semitones. Spread scatters each grain around that interval. Free spread reaches ±12 semitones. Octaves, fifths, major, minor and pentatonic choose intervals over up to two octaves each way. Reverse sets the percentage of grains that run backwards. |
| POSITION, SPRAY, SCAN | Position chooses 20–1300 ms of lookback. Spray adds a random 0–1000 ms. The read path stays inside the recorded loop. Frozen Scan moves the read position backward or forward by up to one second per second. STILL parks it. |
| FREEZE, FOOT MODE, HOLD | Freeze stops writes to the history, including feedback. Set it directly, learn it to a MIDI CC, or assign a footswitch. HOLD assigns the right switch. MOMENTARY freezes while held. LATCH toggles on each press. A manually selected FROZEN keeps the loop frozen after foot release. In Presets Mode, the assigned switch controls Freeze and an unassigned short tap navigates presets. On m8-live-feet-01 and later, a short release in Live Mode also navigates scenes. Hold both switches for the tuner. |
| MOTION RATE, MOTION DEP, GLIDE | A 0.02–5 Hz wave moves each new grain's position by up to ±200 ms and pitch by up to ±0.3 semitone. Glide sweeps each grain up or down by as much as an octave over its life. |
| TONE, FEEDBACK, DRY, WET | Tone shapes the wet output from dark through open at 50 to a high-passed cloud. Feedback rises from decay through long regeneration to a growing cloud and self-sustain. Dry and Wet independently scale the direct input and granular output from mute and −60 to +6 dB. Both default to −2 dB. |
| WIDTH | Each grain gets its own equal-power pan. Zero centers all grains. Maximum spreads launches across the stereo field. |
| SYNC, RHYTHM | FREE uses Density. Rhythm moves from irregular cloud spacing to an even pulse. Sync selects a whole, half, quarter, eighth, sixteenth or thirty-second note, including triplet (T) and dotted (D) variants. Each division follows preset or MIDI-derived Master BPM. The launch clock keeps its local phase. |

## Processing and resources

The 48 kHz stereo dry path uses the current sample. The wet path records 24 kHz mono PCM16 and uses linear interpolation for history and the grain window. The mixer walks a contiguous array of sounding grains. When a grain ends, the last grain fills its place, preserving v14's summation order. The envelope phase marks the last sample, which removes the per-sample lifetime update. Smoothed envelope power sets the gain of the stereo cloud with a floor on the power estimate to preserve sparse grain fades.

The launch routine caches the glide ratio and maximum initial read rate when GLIDE changes. A DENSITY-only edit or tempo change updates the launch clock without recalculating the other coefficients. Running grains retain their original pitch trajectory.

Feedback recirculates that normalized cloud before Tone, Dry and Wet. A 66 Hz high-pass blocks DC and low-frequency buildup. The loop gain rises to 2.66 before losses from stereo summing, filtering and the granular reads. A cubic saturator limits the recirculated signal to 75% of PCM16 full scale. Each new grain reads the colored signal from history. Freeze parks the write head. The existing voices continue, seam-crossing grains taper locally, and recording resumes across a 128-sample blend at 24 kHz.

| Resource | v15 |
|---|---|
| Polyphony | 48 grains in a fixed pool. |
| Private state | 67,596 bytes per instance, down from 67,636. The 1.365 s mono history uses 65,536 bytes. |
| Package and code | 11,940 bytes, including 5,718 bytes of PI32 text. Both are 56 bytes larger than v14. |
| Module stack | 124 bytes for the PI32 entry including saved registers, down from 132. |
| Transport | Zero extra buffered frames. The sample-rate filters contribute about 0.068 ms of group delay at 1 kHz on wet. |
| Execution | Synchronous on CPU0. NEBELMASCHINE submits zero CPU1 jobs. |

The feedback result feeds the next wet tick through the recorder. SPL2 hands results back at block boundaries with an optional worker that shares the phased lane with CAB IR and depends on CPU1 availability and NAM admission. Keeping the main loop in place preserves the feedback timing and avoids a second history or a different fallback render.

### COMPUMULATOR timing

Strict mode with the same published Legacy 0.5.0-alpha firmware, input PCM, controls and 48 kHz codec rate. The captures start at the same internal wet tick. The dense patch uses DENSITY 48, GRAIN SIZE 85 ms, SIZE VAR and FEEDBACK at 100%, GLIDE +12, REVERSE 45%, SPREAD 55%, SHAPE 9, MOTION DEP 27/31 and POSITION 120 ms. The density sweep starts at 1 and reaches 48 via MIDI. The Freeze run uses a footswitch hold, FEEDBACK 85% and one second of input silence to exercise the cloud's decay. The module has no dedicated bypass TAILS control.

| Scenario | DMA / MHz | CPU0 IRQ duty, % | Peak IRQ, µs | Minimum slack, µs | XIP misses |
|---|---|---:|---:|---:|---:|
| Factory | FIXED 8 / 360 | 13.37 → 12.52 | 47.88 → 34.28 | 118.78 → 132.39 | 2,478 → 2,373 |
| Dense | FIXED 8 / 360 | 35.88 → 31.27 | 85.65 → 64.06 | 81.01 → 102.60 | 2,474 → 2,369 |
| Density sweep | FIXED 8 / 360 | 28.27 → 24.92 | 84.63 → 61.91 | 82.03 → 103.75 | 3,699 → 3,529 |
| Freeze and decay | FIXED 8 / 360 | 35.71 → 31.13 | 85.61 → 64.07 | 81.05 → 101.82 | 4,558 → 4,366 |
| POLY24 → Dense | FIXED 8 / 360 | 51.96 → 47.36 | 99.99 → 104.72 | 66.44 → 61.94 | 2,454 → 2,536 |
| POLY24 → Dense | MINIMAL (8) / 360 | 51.98 → 47.37 | 100.01 → 104.73 | 65.55 → 61.93 | 2,479 → 2,536 |
| POLY24 → Dense | FIXED 16 / 360 | 49.37 → 44.77 | 198.58 → 181.51 | 134.75 → 151.82 | 2,609 → 2,605 |
| POLY24 → Dense | FIXED 8 / 396 | 47.26 → 43.08 | 104.40 → 97.33 | 62.27 → 69.33 | 2,549 → 2,552 |
| POLY24 → Dense | FIXED 16 / 396 | 44.89 → 40.71 | 175.23 → 167.44 | 158.11 → 165.89 | 2,557 → 2,608 |

The model recorded zero DMA faults, late or overwritten blocks and DMA gaps across the paired captures. NEBELMASCHINE's measured slot peak in the FIXED 8/360 chain fell from 56.0 to 47.7 µs. The peak of the entire IRQ increased in that pair, while the mean IRQ duty fell by 4.60 percentage points. XIP counts include firmware work. The native LLFX text and audio history reside in SRAM. These runs support keeping DMA8 available with the existing graph policy.

CPU1 scheduled time in the FIXED 8/360 chain averaged 2.27% → 2.17%, with a per-block peak of 2.83% → 2.76%. That time was dispatcher activity, with no CPU1 jobs. The sampled CPU0 IRQ stack peak stayed at 1,056 bytes in that chain. The isolated dense run used 984 → 976 bytes, and the density sweep reached 984 → 1,104 bytes with MIDI activity.

Native instruction tracing put most of the dense-patch work in envelope and history interpolation, seam checks, stereo and energy accumulation, and per-grain advance. Launch and retirement occurred intermittently. At DMA8 the largest steady callback fell from 15,830 to 12,727 instructions. Density-edit blocks fell from 15,568 to 12,203, and callbacks with other parameter edits from 11,700 to 9,647 in the same stimulus. The rate converters, feedback and normalization retained their arithmetic and cadence.

The factory, dense and POLY24 captures matched bit for bit. A separate comparison of the two PI32 packages with identical per-block commands matched across 96,000 stereo frames each at DMA8, DMA16 and DMA128, including Freeze, feedback, tempo, and live edits. In the strict gesture runs, firmware applied MIDI edits 16 to 32 frames apart between versions and footswitch transitions 8 frames apart. Digital impulse latency remained 16 frames at DMA8 for the single module and 20/36 frames in the POLY24 chain at DMA8/16. Analog loopback, sustained DMA8 operation and listening on a physical pedal remain open.

## Rebuild and verification

From the repository root, run the following commands on x86-64 Linux. The first command installs the pinned JieLi toolchain. The SDK checks the native entry, relocation-free text, packed controls and CRC.

```sh
sh tools/setup-toolchain.sh
make nebelmaschine
make nebelmaschine-test nebelmaschine-host-test
cmp build/modules/pedal-effects/nebelmaschine.llfx web/modules/pedal-effects-v1/nebelmaschine.llfx
```

The DSP test compares packaged PI32 against host C at DMA8–128, checks that the pool reaches 48 voices, and covers overlap, regeneration, Dry/Wet isolation, Freeze and tempo divisions. The host model covers editing all 24 LCD parameters through UI 2 and SETUP, MIDI learn, micro presets, Flash preset recall and the chain with POLY PITCH, CAB IR and SCHWARZLOCH.

Build the Legacy profile locally for the matching ELF and run the existing optional stress scenario with the desired DMA size.

```sh
sh tools/build.sh m12-unified
make nebelmaschine
tools/compumulator.sh run --mode strict \
  --firmware build/m12-unified/*-BlackBox.fwsc \
  --scenario tools/compumulator/scenarios/nebelmaschine.json --dma 8
```

## Source and license

Derived from NEBULA's granular core by the NEBULA and OpenPocket contributors, distributed under GPL-3.0-only. The November 2026 COMPUTE port changes the sample rates, memory layout, voice cap, window generation, routing and control interface. The amp and reverb are separate COMPUTE modules. [Upstream engine](https://github.com/isod89/pocket-nebula/tree/ae88e19f9cd84d693ef21ba43e204db8e92eef9a/firmware/apps/nebula) · [Upstream notices](https://github.com/isod89/pocket-nebula/blob/ae88e19f9cd84d693ef21ba43e204db8e92eef9a/NOTICE.md) · [GPL v3](../../../LICENSE)
