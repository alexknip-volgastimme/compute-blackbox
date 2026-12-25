# POLY24 experimental

24-band cubic waveshaper, derived from TNMSCHN ALPHA (Pocket Synth contributors, GPL-3.0-only). 24 kHz mono bank; 48 kHz common TPT resonant VCF, selectable PRE/POST, stereo dry. DRIVE=60 is multiplier four, symmetric cubic shaping. No hard clip mode, no PWM menu. Q is a numeric slider with half-unit labels. RELEASE tracks stable positive zero crossings within each band's range and continues a decaying normalized oscillator when its envelope falls; this is approximate resynthesis, not independent note voices. DRIFT is a modulated per-band first-order all-pass with phase spread and optional smooth random. Filter LFO supports native tempo sync and S&H. Modulation and release default off. No legacy preset constraints. No audio-buffer allocation.

Physical qualification remains outstanding. The filter is a TPT SVF/cascade, not a component-accurate Moog model.

## v16 · FILTER controls and envelope default

FILTER contains DECOUPLE and WIDTH on the pedal and in the Sound Editor. A new instance starts with ENV MODE set to FOLLOW. Saved AD and FOLLOW values keep their existing coordinates and recall normally.

## v2: stronger filter envelope

ENV SENS 0 to +36 dB (default +24 dB) scales only the raw input peak detector at its 1.5 kHz control rate. Clamp before attack/decay smoothing and use the clamped target to choose the time constant. ENV AMOUNT +/-100% now corresponds to +/-6 octaves at full envelope. PRE/POST and LFO remain independent. ENV AMOUNT=0% is neutral at all sensitivity settings.

## v3: resonant-loop saturation

From RESONANCE 65 to 100, a smoothstep increases the strength of a bounded cubic damping term in the resonant TPT SVF stage. A linear predictor estimates the damping and the corrected TPT step solves with that nonnegative damping; the second LP24 stage stays linear. This compresses and colors large resonant oscillations rather than clipping the output. Below the threshold the original linear path is unchanged. No extra controls, buffers, or declared latency; high-resonance processing adds one division in the first VCF stage only. The bank Q and DRIVE are unchanged.

## v4 resource and sound qualification

Baseline is the published v3 at `8c78d6e`. All 24 bandpass recurrences and envelope detectors run at 24 kHz. A separate pass visits exactly the three bands due for their original staggered control update. Coefficients and histories are stored together. The plain-bank path maintains zero-crossing state for live SUB changes. RELEASE retains fractional period tracking and evaluates its reciprocal when the oscillator starts or retunes during a crossfade. DRIFT retains the all-pass update schedule with cached band phase offsets. The 48 kHz VCF keeps its envelope history and updates coefficients when their inputs change. The oscillator retains its original phase and waveform.

Host and packaged PI32 give byte-identical v3 PCM for the 65,536-frame factory, 24-oscillator release and live-edit fixtures at DMA8 and DMA16. The edit fixture includes RESET, routing and Q changes, modulation, sync and release re-entry. A separate host run changed one parameter at a time across all 25 controls and compared 1,799,908 frames with v3.

| Per module | v3 | v4 |
|---|---:|---:|
| Resident image (bytes) | 12,802 | 12,868 |
| Executable payload (bytes) | 7,662 | 7,728 |
| Private state (bytes) | 4,096 | 3,472 |
| Declared latency (frames) | 1 | 1 |

| PI32 instructions per DMA8 block | v3 mean / peak | v4 mean / peak |
|---|---:|---:|
| Factory | 10,750.4 / 13,519 | 6,043.2 / 8,857 |
| 24 release oscillators, POST LP24, maximum drift, resonance and modulation | 19,998.5 / 23,261 | 16,115.5 / 19,333 |
| Live parameter edits | 15,223.3 / 20,842 | 11,804.6 / 16,860 |

COMPUMULATOR strict, 360 MHz, the published `m12-keep-state-01` firmware and the same 24-frequency excitation. Each cell gives actual DMA / average CPU0 IRQ (%) / maximum IRQ (µs). FIXED DMA8 has a 166.67 µs deadline. The tests verify the enabled slot and loaded CRC.

| Preset | Policy | v3 | v4 |
|---|---|---:|---:|
| Factory | 8 | 8 / 35.10 / 95.76 | 8 / 21.18 / 43.59 |
| Factory | 16 | 16 / 32.95 / 150.15 | 16 / 19.05 / 78.22 |
| Factory | MINIMAL | 8 / 35.09 / 95.75 | 8 / 21.20 / 42.77 |
| POST LP24, Q 20, random drift | 8 | 8 / 54.25 / 120.09 | 8 / 45.29 / 89.19 |
| POST LP24, Q 20, random drift | 16 | 16 / 52.10 / 225.88 | 16 / 43.20 / 168.25 |
| POST LP24, Q 20, random drift | MINIMAL | 8 / 54.25 / 120.09 | 8 / 45.35 / 89.75 |
| PRE LP24, Q 2, sine drift | 8 | 8 / 52.56 / 120.43 | 8 / 43.77 / 89.06 |
| PRE LP24, Q 2, sine drift | 16 | 16 / 50.42 / 225.81 | 16 / 41.63 / 168.61 |
| PRE LP24, Q 2, sine drift | MINIMAL | 8 / 52.56 / 120.44 | 8 / 43.79 / 90.31 |

All nine v4 strict runs finished with the module active, zero late or overwritten blocks and no DMA faults. These measurements describe the emulator. Hardware timing and physical audition remain unverified.

Run `python3 tests/poly24.py build/modules/pedal-effects/poly24.llfx` for the host and target-model comparison, and `python3 tests/poly24_strict.py <firmware.fwsc> build/modules/pedal-effects/poly24.llfx` for the matrix. The strict test needs the matching `compute.elf` beside the firmware package for slot and image inspection.

## v6: release transposition

TRANSREL (manifest TRANSRELEASE) selects −12…+12 semitones, default 0. TRANSDELAY selects 0…1000 ms, TRANSTIME 0…10000 ms, both in 5 ms increments and default zero. Each tracked band starts its own timer when its release oscillator engages. The delay keeps the original pitch. At zero glide time the increment changes immediately; otherwise an ease-out in semitones reaches the target at the selected time. The existing oscillator phase, amplitude decay, crossfade and filter are retained. The control updates run at the existing staggered 3 kHz cadence. No additional audio buffers or declared latency. New fields are appended at bits 174, 179 and 189; display order places them after RELEASE without moving existing descriptor coordinates. The current firmware only supports equality and masks of values 0…15 for visibility; the new controls remain visible rather than introducing an extra switch or requiring a firmware update.

Private state grows by 120 bytes (3472 → 3592). The neutral setting retains the previous DSP arithmetic; the existing v3 parity fixtures and new frequency, delay, neutral and DMA parity tests must pass before publishing. Physical audition and worst-case DMA timing with active transposition remain to be verified.

## v7: lower filter bank and release cost

The plain bank processes each band in one pass, preserving the staggered updates and zero-crossing history needed for live edits. Each release oscillator reuses its frozen reference for reattack detection. The fully wet path converts its common output once. The module ID, parameter layout, processing rates and one-frame latency are unchanged.

| Per instance | v6 | v7 |
|---|---:|---:|
| Executable bytes | 8,552 | 8,532 |
| State bytes | 3,592 | 3,496 |
| Package bytes | 14,108 | 14,088 |
| PI32 instructions per DMA8 block, factory mean / peak | 6,324 / 9,285 | 5,338 / 8,222 |
| 24 release oscillators, mean / peak | 17,169 / 20,737 | 15,067 / 18,305 |
| 24 release oscillators with octave glide, mean / peak | 17,355 / 20,653 | 15,258 / 18,221 |

The host and PI32 PCM tests cover DMA8/16, including v6 reference renders for glide and live switching between the two bank paths. In COMPUMULATOR strict with m12-memory-01, MINIMAL settled at 8. MINIMAL and FIXED 8/16 completed without late or overwritten blocks or DMA faults. Stereo samples matched v6 with equal silent startup time for free-running modulation.

At FIXED 8, mean CPU0 audio IRQ usage fell from 21.16% to 18.80% at defaults and from 45.79% to 42.56% with POST LP24, DRIFT and octave glide. Whole IRQ peaks changed from 47.59 to 53.32 µs and 98.59 to 98.23 µs respectively, against a 166.67 µs deadline. These are emulator observations. Physical pedal timing remains unverified.

## v8: fundamental, early takeover and chaotic drift

FUNDAMENTAL (0–100, default 0) selects the lowest persistent local maximum of the existing 24-band spectrum and adds its unshaped signal, with hysteretic selection and a smoothed band crossfade. This is a band-limited estimate, not note identification; the existing bank begins at 80 Hz. SUB and OCT UP retain their algorithms. TAKEOVER (0–100, default 0) precedes RELEASE; zero waits for a qualified falling envelope, halfway can take over the sustain, and maximum starts at stable period acquisition. Early voices follow input amplitude and pitch until decay; RELEASE and TRANSREL/TRANSDELAY/TRANSTIME begin at decay, not during the held voice. Entry fades are 8–35 ms to 95%, with fresh tracking on RELEASE enable/disable.

DRIFT PHASE is replaced by CHAOS (0–100, default 0). The periodic modulation spans 360 degrees across the bank; CHAOS blends in independent faster random motion. NOISE is the fourth DRIFT WAVE. Two bounded all-pass lattices per band give a deeper phase sweep at high DRIFT without pitch shifting or audio buffers. ENV AMOUNT now extends to +200% (12 octaves), preserving the prior transfer function in the old range; the cutoff still saturates at 30 Hz–12 kHz.

The development snapshot layout is intentionally revised; recreate old POLY24 presets if needed. State is 4,104 bytes; declared one-frame latency is unchanged. The v8 host/native regression exercises the changed controls and retains the old neutral PCM hash; physical listening and worst-case real-hardware DMA qualification are required before treating the sound as final.

## v9: stereo voices, decoupled post VCF, RAW-triggered AD

VOICES replaces Bank. SPREAD 0–100 uses fixed pseudorandom balanced pairs with independent monotonic equal-power pan curves; bands 0 and 1 stay centered, the remaining 22 are hard-panned at maximum (11 per side). DECOUPLE after RESONANCE raises the right cutoff by 0–2 octaves while the left keeps the original cutoff; a shared ENV and LFO drive both, with separate filter and DC states. POSITION is removed; VCF is always POST. The mono fast path remains when spread and decouple are inactive. UNSTABLE is a rename of CHAOS, with the modulation unchanged.

FUNDAMENTAL now raises the existing shaped lowest voice by up to +12 dB, using both live and release envelope for selection. No unprocessed input, separately added second harmonic, or SUB/OCT UP gain change. TAKEOVER follows RELEASE, with OFF and 0–2000 ms from stable period qualification (10 ms steps, encoded as 1–201; zero means OFF). TRANSDELAY is removed and transposition begins at decay. RELEASE time and glide retain their meanings.

ENV uses the ABI 1.4 RAW INPUT sidechain before gate and all effects. A fast peak detector with a 15 ms falling-peak hold, slower reference and 35 ms retrigger guard qualifies a new attack independently of sensitivity. The AD starts immediately, captures velocity for 15 ms and then decays monotonically without following the held signal. Detached tails with no raw pointer do not retrigger. Input audio remains the graph signal. State 4,500 bytes; no new audio buffers and unchanged declared latency. Old experimental parameter layouts are not migrated. Physical listening, stereo gain and full real-hardware deadline qualification remain necessary.

## v10: resynthesis gain and parallel stereo VCF

LOWER and UPPER replace SUB and OCT UP; algorithms and ranges are unchanged. FUNDAMENTAL increases the shaped lowest voice by up to +15 dB, with no attenuation of other voices. RESYNTH GAIN (-24…+12 dB, 0 dB default) follows oscillator crossfade after shaping, without scaling LOWER/UPPER, and applies to both TAKEOVER and RELEASE. No gain change on the live signal at zero oscillator mix.

VCF MODE (SPLIT default, PARALLEL) follows FILTER. SPLIT retains v9 routing: A-left, B-right. PARALLEL averages A and B for each channel, each with separate filter state; coefficient calculations are shared. Only two VCFs are necessary for mono bank input, or one per distinct input at DECOUPLE=0; four VCFs (eight SVFs for LP24) are used only with stereo spread and separated cutoffs. WIDTH after DECOUPLE is a wet-only 0–100% mid/side blend, default 100, including with VCF off. No attenuation of the dry path. At maximum resonance the positive linear damping falls from .08 to .03 and saturation damping is relaxed; the existing response is retained through 75%. No intentional self-oscillation. ENV, DRIFT, release glide and SPREAD distribution retain v9 algorithms.

State 4,552 bytes, 232 snapshot bits, no added audio buffers, same declared latency. Development snapshot layouts are not migrated. Host/native tests cover routing, gain, silence, DMA parity and separate split/parallel stress fixtures. Physical pedal timing and listening remain necessary.

## v11: selectable filter envelope

ENV MODE (AD default / FOLLOW) appears before ENV AMOUNT in the filter section. AD preserves v10's triggered velocity-sensitive attack and decay. FOLLOW uses the same physical RAW INPUT peak detector and short peak hold, with continuous asymmetric attack/decay smoothing; no second envelope is computed. Both modes share ENV AMOUNT, SENS, ATTACK and DECAY, the two cutoff smoothers, and the same modulation of all active VCFs. Mode changes preserve the current envelope and filter state; switching from FOLLOW to AD enters decay without a synthetic trigger. The existing 232 snapshot bits stay in place, with ENV MODE appended at bit 232. State grows four bytes to 4,556; no audio buffers or latency added. Host and native tests cover sustain, silent raw input, negative sweep, live mode switching and DMA parity. Physical audition remains necessary.

## v12 performance and parity

The single-pass bank also handles SPREAD, LOWER and UPPER when articulation, DRIFT, FLATTEN and FUNDAMENTAL are off. It retains the sub-octave phase and envelope history for live edits. In the full bank the staggered control loop updates DRIFT for three bands per tick, testing the same amplitude as the audio loop after the release crossfade. The two main VCF paths share code across routing modes. PARALLEL still evaluates four independent filters when required. Parameter changes reuse the cached snapshot for the difference mask. The 233 control bits, rates, one-frame latency and ABI are unchanged.

Run `python3 tests/poly24.py build/modules/pedal-effects/poly24.llfx` for the host and PI32 v11 PCM fixtures and `python3 tests/poly24_strict.py <firmware.fwsc> build/modules/pedal-effects/poly24.llfx` for the firmware matrix. COMPUMULATOR STRICT, m12-memory-01 at 360 MHz, two 24-band decays over 65,536 frames. Each cell gives v11 → v12. CPU is whole audio IRQ occupancy. Peak percent is peak IRQ time divided by the nominal block deadline. Slack is the independently observed minimum.

| Scenario | CPU mean % | Peak % | IRQ peak µs | Slack µs |
|---|---:|---:|---:|---:|
| FIXED 8 default | 20.05 → 19.77 | 33.38 → 30.85 | 55.64 → 51.42 | 111.02 → 114.59 |
| FIXED 8 spread + octaves | 34.56 → 22.43 | 52.93 → 34.85 | 88.21 → 58.09 | 78.45 → 108.02 |
| FIXED 8 full bank, four LP24 | 60.33 → 56.80 | 75.15 → 70.73 | 125.25 → 117.88 | 41.40 → 48.78 |
| MINIMAL full bank, DMA8 | 60.34 → 56.81 | 75.16 → 70.74 | 125.27 → 117.90 | 41.39 → 48.77 |
| FIXED 8 with glide | 59.95 → 56.66 | 74.35 → 70.20 | 123.92 → 117.00 | 42.75 → 49.66 |
| FIXED 16 with glide | 57.78 → 54.62 | 66.91 → 62.95 | 223.02 → 209.85 | 109.91 → 123.48 |
| FIXED 32 with glide | 57.17 → 54.02 | 62.68 → 58.27 | 417.88 → 388.48 | 248.78 → 278.19 |
| FIXED 8 live MIDI edits | 46.20 → 44.38 | 70.66 → 69.16 | 117.77 → 115.26 | 47.77 → 51.41 |

Bytes per instance or image: state 4,556 → 4,460, PI32 frame including saved registers 224 → 196, sampled CPU0 IRQ stack 1,056 → 1,028, executable 13,904 → 13,766, package 23,204 → 23,066. PI32 full-bank DMA8 mean/peak instructions fell from 25,280/26,642 to 23,459/24,887. The short tone probe with RELEASE and no spread saw a small peak increase from 17,059 to 17,178.

Eight steady STRICT renders matched v11 bit for bit with equal silent warm-up (24 frames of startup difference at DMA8, 32 at DMA16/32). The single-instance matrix checks for new faults during playback. Boot counters can already be nonzero before measurement on both versions. In an additional overload test with two instances (glide into spread + octaves, enabling RELEASE on the second via MIDI), MINIMAL promoted DMA8 to 16 after four late blocks on v12. Starting at FIXED 16 or 32 avoided late blocks over 196,608 frames with minimum slack of 7.82 or 29.29 µs respectively. These are emulator observations. Physical timing and listening remain unverified.

## v13: simplify post VCF

Remove VCF MODE and its four-VCF PARALLEL topology, including the crossed filter states, processing and mode transition. The existing SPLIT sound is retained: one base-cutoff VCF on L, one decoupled VCF on R (a single VCF for mono input with identical cutoffs). LP24 uses two serial SVF sections per VCF. WIDTH still collapses the processed wet stereo output to mono, so both resonances are available at WIDTH=0. SPREAD, both ENV modes, resonance and the other v12 optimizations are unchanged. State decreases from 4,460 to 4,416 bytes. No added latency. Removing the descriptor compacts the development snapshot to 232 bits; controls after the removed bit move one bit earlier, so recreate/check old presets. Regression preserves the known default, SPLIT and spread PCM fingerprints and verifies the other cases across host/native DMA8/16. Physical timing remains unverified.

## v15: factory preset

Factory preset: DRIVE 60, FUNDAMENTAL 80, LOWER/UPPER 70, Q 20 (raw 40), FLATTEN 80, WIDTH/SPREAD 0, TRANSRELEASE +12 st (raw 24), TAKEOVER off, ATTACK/RELEASE/TRANSTIME 0 ms, RESYNTH GAIN 0 dB, DRIFT/UNSTABLE 0, DRIFT RATE 0.50 Hz, SINE, FILTER off, DRY mute, WET -12 dB. Hidden settings, parameter layout, DSP, state size and latency are unchanged. Existing saved parameter values are unaffected. Earlier regression fingerprints use their historical factory values explicitly; the v15 factory case separately checks host/native and DMA8/16 parity.

## v17: filter LFO tempo sync

With FILTER on, SETUP contains SYNC OFF/ON. LFO RATE selects the original
free rate or one of 18 note divisions at the same position in LFO. Both
values are saved independently. The v13–v16 positional snapshot maps native
LFO SYNC to the switch and division. The module retains the 32-byte port,
4,416-byte state and one-frame latency. [POLY24 v16](../../archive/llfx/poly24/poly24-v16.llfx)
