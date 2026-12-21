# UNI-VIBE v1 on COMPUTE

The synchronous CPU0 module (ID `0x55564231`, 48 kHz) models the four measured small-signal phase splitters of one late-1960s Shin-ei pedal. Its incandescent lamp and CdS dynamics are a parametric reconstruction. The direct audio path adds zero frames. Each instance reserves both filter histories so stereo can start without allocating audio memory. In settled mono only the left cascade and its lamp run.

## Circuit and optical calibration

Darabundit, Wedelich and Bischoff give the four capacitances, gains and LDR bounds in Table 1. The resistance means set the nominal calibration anchors. They are ensemble means from the paper; using them at 25% normalized illumination is a modeling choice.

| Stage | Cp | Emitter gain | Collector gain magnitude | Bright / mean / dark (kΩ) |
|---|---:|---:|---:|---:|
| 1 | 15 nF | 1.01 | 1.11 | 12.7 / 405 / 2790 |
| 2 | 220 nF | 0.98 | 1.09 | 6.86 / 233 / 2590 |
| 3 | 470 pF | 0.97 | 1.10 | 7.69 / 290 / 3320 |
| 4 | 4.7 nF | 0.95 | 1.09 | 6.22 / 240 / 4160 |

For source amplitudes −β and +α the divider gives `(α Zc − β Ze)/(Zc + Ze)`, where `Zc = 1/(s Cp)` and `Ze = 4700 + RLDR + 1/(s Cdc)`. Cdc is modeled as 1 µF. This has one shared pole and different high- and low-frequency gains. The implementation uses one trapezoidal low-pass state and a feedthrough per stage. The unprewarped bilinear transform preserves stability even for poles above Nyquist. The host test compares measured complex impulse responses with the independently evaluated impedances over 180 frequency bins at bright, nominal and dark settings. The DSP models linear branch gains, without an input drive or the paper’s separately fitted asymmetric clipping.

A squared lamp drive, one thermal state, light-dependent asymmetric cell response and a cubic conductance law give four distinct resistance trajectories. The 20 ms lamp time, cell times, intensity taper and bias calibration are approximations. The per-cell extremes and gains are measured. In CHORUS, dry and shifted signals sum with equal positive weights. VIBRATO uses the shifted signal with fixed level compensation. At −18 dBFS RMS, the mode-to-mode differences were 0.97 dB on the guitar-register multitone and 1.29 dB on white noise. VOLUME multiplies both mix weights equally.

At 4 Hz and full intensity LDR1 reached 1.24 MΩ, close to the roughly 1.2 MΩ crest on Fig. 8. At 2 Hz and 70%, phase-aligned white-noise spectra over 64 cycles located the upper valley at roughly 94–7875 Hz and the lower valley near 156 Hz at the bright peak. At the dark extreme the lower valley descends below the audible band. Fig. 9 provides a visual comparison; the publication does not provide the source recordings or four complete sets of waveforms. The three listening-test settings (0.99 Hz/100%, 1.89 Hz/70%, 4.85 Hz/50%) are exercised with exact oscillator frequencies in the host probe.

The control period is 16 audio samples (3 kHz), independent of DMA. Each pole interpolates continuously. A 5 Hz stereo-input noise comparison in the default mono configuration gave −53.1, −46.5, −40.2 and −34.1 dBr relative to sample-rate optical integration at 6, 3, 1.5 and 0.75 kHz respectively. A shared phase accumulator, cached controls and one audio cascade per active channel keep filter and LFO work bounded. The 256-sample stereo transition starts from a copy of the running history. The 16-byte retained prefix contains only switch state.

## Strict COMPUMULATOR

Legacy target, 360 MHz, synthetic 12,000-frame reference input, Atlanta short IR and the catalog NAM DUAL reference A2-Lite capture. Each nonempty case requires the enabled mask and execution samples from the requested packages. NAM cases also require CPU1 jobs and a bound short CAB. The live test uses MIDI CC21 and checks the firmware’s control hash at both ends and during the stereo interval. Stable and experimental firmware bytes were verified against their published packages before testing.

### Recommended 0.5.2-dma3

| Graph | Request | Actual DMA | CPU0 IRQ mean % | Peak IRQ µs | Min slack µs | Admission estimate, ticks | Late / overwritten / gap frames |
|---|---|---:|---:|---:|---:|---:|---|
| empty | FIXED8 | 8 | 3.36 | 11.76 | 154.91 | — | 0 / 0 / 0 |
| empty | MINIMAL | 8 | 3.36 | 11.78 | 154.89 | — | 0 / 0 / 0 |
| mono | FIXED8 | 8 | 6.98 | 18.17 | 148.49 | — | 0 / 0 / 0 |
| mono | MINIMAL | 8 | 6.99 | 18.19 | 148.47 | — | 0 / 0 / 0 |
| stereo | FIXED8 | 8 | 9.06 | 21.96 | 144.39 | — | 0 / 0 / 0 |
| stereo | MINIMAL | 8 | 9.07 | 21.98 | 144.69 | — | 0 / 0 / 0 |
| mono-chain | FIXED8 | 8 | 54.37 | 115.02 | 51.64 | 3682 | 0 / 0 / 0 |
| mono-chain | MINIMAL | 8 | 51.09 | 106.61 | 60.05 | — | 0 / 0 / 0 |
| stereo-chain | FIXED8 | 8 | 56.46 | 118.81 | 47.85 | 3682 | 0 / 0 / 0 |
| stereo-chain | MINIMAL | 8 | 53.17 | 109.74 | 56.93 | — | 0 / 0 / 0 |

### Experimental 0.6.1-parallel

Build `37a528857354` passed all 15 cases at DMA8, including four live edits and the footswitch scenario. There were no additional DMA faults or NAM worker misses during capture. The muted FIXED8 cold probe retained three diagnostic increments for one initial timing overrun on the stereo chain. The scheduler retried once before opening audio.

| Graph | Request | Actual DMA | CPU0 IRQ mean % | Peak IRQ µs | Min slack µs | Admission estimate, ticks | Late / overwritten / gap frames |
|---|---|---:|---:|---:|---:|---:|---|
| empty | FIXED8 | 8 | 3.33 | 8.15 | 158.52 | — | 0 / 0 / 0 |
| empty | MINIMAL | 8 | 3.35 | 8.16 | 158.49 | — | 0 / 0 / 0 |
| mono | FIXED8 | 8 | 6.65 | 15.17 | 151.49 | — | 0 / 0 / 0 |
| mono | MINIMAL | 8 | 6.67 | 17.78 | 148.88 | — | 0 / 0 / 0 |
| stereo | FIXED8 | 8 | 8.73 | 21.55 | 145.11 | — | 0 / 0 / 0 |
| stereo | MINIMAL | 8 | 8.73 | 21.56 | 145.10 | — | 0 / 0 / 0 |
| mono-chain | FIXED8 | 8 | 53.81 | 109.34 | 56.88 | 3685 | 0 / 0 / 0 |
| mono-chain | MINIMAL | 8 | 50.55 | 102.18 | 64.04 | — | 0 / 0 / 0 |
| stereo-chain | FIXED8 | 8 | 55.89 | 113.16 | 53.50 | 3686 | 0 / 0 / 0 |
| stereo-chain | MINIMAL | 8 | 52.62 | 107.51 | 58.23 | — | 0 / 0 / 0 |

Live mono → stereo → mono edits on the full chain retained at least 48.89 µs of slack in FIXED8 and 55.94 µs in MINIMAL. The same module binary also passed the mono and stereo NAM/CAB chains in FIXED8 and MINIMAL on Modern at DMA8.

### Historical regression on 0.6.0-parallel (withdrawn)

| Graph | Request | Actual DMA | CPU0 IRQ mean % | Peak IRQ µs | Min slack µs | Admission estimate, ticks | Late / overwritten / gap frames |
|---|---|---:|---:|---:|---:|---:|---|
| empty | FIXED8 | 8 | 3.37 | 11.79 | 154.88 | — | 0 / 0 / 0 |
| empty | MINIMAL | 8 | 3.38 | 11.81 | 154.86 | — | 0 / 0 / 0 |
| mono | FIXED8 | 8 | 6.67 | 15.70 | 150.97 | — | 0 / 0 / 0 |
| mono | MINIMAL | 8 | 6.69 | 15.81 | 150.46 | — | 0 / 0 / 0 |
| stereo | FIXED8 | 8 | 8.74 | 18.93 | 147.73 | — | 0 / 0 / 0 |
| stereo | MINIMAL | 8 | 8.78 | 18.95 | 147.71 | — | 0 / 0 / 0 |
| mono-chain | FIXED8 | refused | — | — | — | 4205 | admission faults: 3 |
| mono-chain | MINIMAL | 16 | 67.34 | 242.33 | 89.98 | — | 0 / 0 / 0 |
| stereo-chain | FIXED8 | refused | — | — | — | 4205 | admission faults: 3 |
| stereo-chain | MINIMAL | 16 | 69.41 | 245.39 | 87.94 | — | 0 / 0 / 0 |

The isolated provisional `slot0.ticks8` was 111 for either cold preset on recommended firmware. On that build both reached the firmware’s shared minimum of 480 ticks (20 µs). The aggregate admission estimate is recorded only when the host runs that probe. The unmeasured entries are marked with a dash. On that build FIXED8 the full chain also refused a synchronous no-op control in place of UNI-VIBE. NAM and CAB alone passed. The low IRQ measurements of the rejected graph were excluded.

With live mono → stereo → mono edits, recommended firmware stayed at DMA8 in both policies. The full-chain worst peak was 122.31 µs in FIXED8, and 112.24 µs in MINIMAL. On the withdrawn build the full chain executed live edits at DMA16 in MINIMAL. See `tests/optical_vibe_strict.py` for the individual scenarios; the script exits unsuccessfully for a refused graph.

## Interface and compatibility

The normal LLFX list has eight musical controls. Two mutually exclusive physical-rate/division pairs keep their values at independent stable coordinates. The host appends SCENE, SYNC and LATCH to SETUP. The host’s right-switch counter and cancellation epoch govern A/B, and a reset resynchronizes the event counters. The 54,000-frame strict footswitch scenario verifies accepted press/release, scene bypass and reactivation. The real firmware menu/LLP test checks both four-row windows, SETUP and recall of hidden values. The editor tests exercise the production USB and BLE clients with the host model. Stable-coordinate MIDI was exercised in the strict scenarios. The SDK supplies MIDI learn and physical button bindings; the current source exposes no separately named Macro interface.

The old LEGACY module has ID `0x56494245`, version 3. Existing presets continue to resolve to that ID while the old package is installed. If it is absent the host records a missing module. Installing the new ID does not translate saved parameters or assignments. Manual replacement changes the sound and requires reassigning controls.

## Reproduction and sources

Build with `make build/modules/pedal-effects/optical-vibe.llfx`. Run `python3 tests/optical_vibe.py` (NumPy and a host C compiler), then `python3 tests/optical_vibe_strict.py PATH/TO/firmware.fwsc OUTPUT_DIRECTORY` with its matching compute.elf in the same directory. With the SPL2 host fixture built, run `build/host/spl2 --effect-menu build/modules/pedal-effects/optical-vibe.llfx` and `python3 tests/effect_menu_browser.py build/modules/pedal-effects/optical-vibe.llfx`.

- Champ Darabundit, Russell Wedelich and Pete Bischoff, *Digital Grey Box Model of the Uni-Vibe Effects Pedal*, DAFx-19 (2019), CC BY 3.0. The impedance reduction and optical approximation are this implementation’s own. [Author’s PDF](https://ccrma.stanford.edu/~champ/files/DAFx2019_paper_31.pdf) · [License](https://creativecommons.org/licenses/by/3.0/)
- Woody Herman, Eventide, *What’s So Special About the Uni-Vibe?* Context on lamp asymmetry, non-flat stages and frequency-dependent amplitude. [Article](https://www.eventideaudio.com/blog/whats-so-special-about-the-uni-vibe/)
- Ryan Billing, with Guitarix modifications by Andreas Degert, *Vibe Effect*, GPL-2.0-or-later. Reference for lamp/CdS dynamics, coupling capacitor and transistor branch topology. No source code or tables copied. [Source](https://github.com/brummer10/guitarix/blob/master/trunk/src/plugins/vibe.cc)

Physical acceptance remains open for perceived sweep depth, the two pulses at the published settings, real switch and stereo transitions and sustained DMA8 operation with NAM/CAB.

Package 7292 bytes, per-instance state 240 bytes, snapshot 16 bytes, CRC-32 0xac71c924, SHA-256 `6011f293bdd36fd80cde2a0fab2785a1b28ab350bf026e4db3ae19feba39b012`.
