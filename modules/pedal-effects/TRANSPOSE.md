# TRANSPOSE v1

Pitch · 48 kHz · ABI 1.4 · ID `0x54524e53`. Place before NAM for direct pick response. The shifted signal is mono and dry retains stereo. No worker or minimum DMA request.

| Page | Control | Range | Default |
|---|---|---|---|
| 1 | SHIFT | −12 to +12 st | −2 st |
| 1 | ATTACK | 0–100% | 50% |
| 1 | VOLUME | −12 to +6 dB | 0 dB |
| 2 | MIX | 0–100% | 100% |
| 2 | DETUNE | −100 to +100 ct | 0 ct |

DETUNE tunes the one SOLA voice, including at SHIFT 0. Try ±7 ct with MIX 50%. The ratio is `2^((SHIFT + DETUNE/100)/12)`. At net zero pitch or zero MIX the level control acts on the direct stereo input. Unity level preserves every bit. Edits ramp over 64 frames (1.33 ms). The five byte-aligned fields store the displayed value minus its minimum. UI 2 labels provide units on numeric sliders.

The SDK fast/slow attack follower listens to RAW INPUT, falling back to the slot input when detached. RAW precedes Gate. Only the signal admitted to the slot supplies audio to the 2.2 kHz high-pass filter. The positive envelope difference shapes a short burst with a 3 ms decay and 30 ms retrigger guard. ATTACK 0 skips this path. The full-band input always feeds the shifter. MIX scales the sum of shifted sound and recovered pick, then VOLUME trims the result.

One 4096-frame history serves both heads. The 1524-frame grain has integral half-period anchors. A 1600-frame alignment search spans a low B cycle. The same 24-pair peak work limit applies as in POLY PITCH. After 4096 consecutive frames below −78 dBFS (or cold start), a downshift begins on the near tap alone. Delay grows at 1−ratio samples per frame until the normal overlap reaches full weight at the half-grain boundary. Reversing direction during startup fades to the usual pair before wrap. Upward shifts use ordinary SOLA. Latency varies with phase and direction. The declared 3 frames represent the initial downshift tap.

## Measurements

Host and model evidence only. Run `make transpose-test` for cent-grid, level, muting, transition and spectral checks. Native PI32 vs host C and DMA8 vs DMA16 were also compared with `tests/pedal_effects.py`. The defaults use 16,812 state bytes and a 10,900-byte LLFX including numeric labels. POLY PITCH v5 and v6 each use 16,724 state bytes, with packages of 4,440 and 4,430 bytes.

* On 2 s tones at 30.87, 41.2, 82.4, 110, 220 and 440 Hz, the largest measured peak error over −1, −2, −5, −7, −12, +1, +2, +7 and +12 st was under 0.5 ct (Hann, last 1.75 s, interpolated FFT peak). Original-frequency projection was at least 44 dB below the target. At 440 Hz and zero SHIFT, DETUNE ±1, ±7 and ±100 ct gave ≤0.08 ct error. These are isolated tones. Chords can still exhibit moving sidebands.
* After 100 ms of silence, 440 Hz at 0.18 FS exceeded 0.001 FS with ATTACK 0 at frames 4/4/5/5/7 for −1/−2/−5/−7/−12 st. With ordinary startup and identical search those figures were 289/592/595/116/237. No delayed second impulse above 0.001 FS on the downshifts. Upward shifts retain phase-dependent gaps and can repeat a pick (159–453 frames to the tone in this test).
* A 110 Hz pluck with decaying noise gave first-3-ms high-band RMS of −33.1/−32.2/−30.3 dBFS at ATTACK 0/50/100 vs −31.6 input. A 2.2 kHz high-pass attenuates 440 Hz by 28 dB and 3.5 kHz by 0.6 dB. Synthetic material also covered open and power chords, palm mute, 75 ms strikes, legato, bends and bass E/B.
* Five [Guitar-TECHS DI loops and attribution](https://github.com/alexknip-producer/pitschmaschine/blob/049b8bbcae5870d5dd74d0b66f0f1b72eda1bdb8/assets/loops/ATTRIBUTION.md) at 48 kHz covered chug, riff, chords, arpeggio and lead. At −2 st the near head raised the first 20 ms RMS by 4.5–5.9 dB over ordinary startup. Peak ≤0.71 FS with ATTACK 100, VOLUME 0. Full-scale broadband noise can exceed DAC full scale (2.17 FS in a stress run, 4.33 FS at +6 dB). The 8 FS graph retained headroom. Trim before a narrow input or DAC.
* POLY PITCH v6 uses the signed widget (wire 0…48, zero at 24) and the existing 3–603 ms ratio slew. Host PCM matched archived v5 at −12/0/+12 st on all five loops. Strict FIXED8 at −12 st matched exactly. MINIMAL started almost eight frames apart and did not null.

## COMPUMULATOR strict

[All runs](../../docs/evidence/transpose-v1.csv) used the distributed 0.5.2-dma3 Legacy FWSC, 360 MHz, 1500 ms warmup, 4800 silent frames then 0.5–1.0 s of chug.wav resampled to mono PCM16 at 48 kHz. DI PCM SHA-256 `4e3ca540bf68c3a146d4a0b41d7f8d9f5fc6a664cedcf5f5d9af3f90719b78ca`. Each scenario required execution samples for all listed packages. Both MINIMAL and FIXED8 held DMA8 with zero late or overwritten blocks and zero gap frames. CPU1 is scheduled time, including dispatcher. SRAM columns sum declared synchronous state and resident images separately, excluding optional CAB Long state. No matching ELF was distributed, so firmware counters, stack and heap high-water are unavailable.

A0/A50/A100 denote ATTACK percentages at −2 st. Baseline uses ordinary startup with the same search and transient path. FIXED8 CPU0 IRQ duty rose by 0.34 percentage points for near startup and 1.36 points for restoration. Peak IRQ varies with alignment and concurrent work. NAM uses the stock A2-Lite reference at Input Gain 100 and Atlanta CAB IR Short. NAM rebalances across cores. With TRANSPOSE A50 the chain peaked at −15.92 dBFS and changing A0 to A50 changed RMS by +0.002 dB. Bypass at frame 8000 and re-enable at 18000 matched empty-chain PCM over frames 9800–16999. POLY PITCH MIDI CC21 values 0/127/64 at frames 8000/14000/22000 with GLIDE 30 diverged from the steady control at frame 8024. Physical expression, converter peaks, subjective attack and timing remain pedal checks.
