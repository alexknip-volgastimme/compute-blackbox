# NEBELMASCHINE

NEBELMASCHINE turns a rolling mono recording into a stereo cloud of up to 48 overlapping grains. Every grain has its own duration, read position, direction, glide and pan.

Choose **Reverb → NEBELMASCHINE** in the [editor library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) or press **REV** on the pedal. Update an installed copy to [v12](../../../web/modules/pedal-effects-v1/nebelmaschine.llfx) to move it from SFX to Reverb. The audio code and preset layout are unchanged from v11.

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

The 48 kHz stereo dry path uses the current sample. The wet path records 24 kHz mono PCM16 and uses linear interpolation for history and the grain window. An active slot list bounds the processing cost to the voices that are sounding. Smoothed envelope power sets the gain of the stereo cloud with a floor on the power estimate to preserve sparse grain fades.

Feedback recirculates that normalized cloud before Tone, Dry and Wet. A 66 Hz high-pass blocks DC and low-frequency buildup. The loop gain rises to 2.66 before losses from stereo summing, filtering and the granular reads. A cubic saturator limits the recirculated signal to 75% of PCM16 full scale. Each new grain reads the colored signal from history. Freeze parks the write head. The existing voices continue, seam-crossing grains taper locally, and recording resumes across a 128-sample blend at 24 kHz.

| Resource | v8 |
|---|---|
| Polyphony | 48 grains in a fixed pool. |
| Private state | 67,636 bytes (66.05 KiB) per instance. The 1.365 s mono history uses 65,536 bytes. |
| Transport | Zero extra buffered frames. The sample-rate filters contribute about 0.068 ms of group delay at 1 kHz on wet. |
| Execution | Synchronous on CPU0. NEBELMASCHINE submits zero CPU1 jobs. |

### COMPUMULATOR timing

Strict mode at 360 MHz on `m8-panel-library-01`, with one NEBELMASCHINE instance, Density 48, maximum feedback and variation, Freeze transitions and MIDI edits. Each run captured 96,000 frames with zero late or overwritten blocks and zero DMA gaps.

| DMA | Peak audio IRQ | Share of block period |
|---|---:|---:|
| 8 | 65.98 µs | 39.6% |
| 16 | 126.43 µs | 37.9% |
| 32 | 244.99 µs | 36.7% |
| 64 | 474.42 µs | 35.6% |
| 128 | 938.33 µs | 35.2% |

These timings are emulator measurements for the tested graph.

## Rebuild and verification

From the repository root, run the following commands on x86-64 Linux. The first command installs the pinned JieLi toolchain. The SDK checks the native entry, relocation-free text, packed controls and CRC.

```sh
sh tools/setup-toolchain.sh
make nebelmaschine
make nebelmaschine-test nebelmaschine-host-test
cmp build/modules/pedal-effects/nebelmaschine.llfx web/modules/pedal-effects-v1/nebelmaschine.llfx
```

The DSP test compares packaged PI32 against host C at DMA8–128, checks that the pool reaches 48 voices, and covers overlap, regeneration, Dry/Wet isolation, Freeze and tempo divisions. The host model covers editing all 24 LCD parameters, MIDI learn, micro presets, Flash preset recall and the chain with POLY PITCH, CAB IR and SCHWARZLOCH.

Build M8 locally for the matching ELF and run the stress scenario with the desired DMA size.

```sh
make m8 nebelmaschine
tools/compumulator.sh run --mode strict \
  --firmware build/m8-panel-library-01/*-BlackBox.fwsc \
  --scenario tools/compumulator/scenarios/nebelmaschine.json --dma 8
```

## Source and license

Derived from NEBULA's granular core by the NEBULA and OpenPocket contributors, distributed under GPL-3.0-only. The November 2026 COMPUTE port changes the sample rates, memory layout, voice cap, window generation, routing and control interface. The amp and reverb are separate COMPUTE modules. [Upstream engine](https://github.com/isod89/pocket-nebula/tree/ae88e19f9cd84d693ef21ba43e204db8e92eef9a/firmware/apps/nebula) · [Upstream notices](https://github.com/isod89/pocket-nebula/blob/ae88e19f9cd84d693ef21ba43e204db8e92eef9a/NOTICE.md) · [GPL v3](../../../LICENSE)
