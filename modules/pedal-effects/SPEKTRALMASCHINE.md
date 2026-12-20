# SPEKTRALMASCHINE — additive motion alpha

## v16 · RAW INPUT attacks on 0.5.2-dma3

DUCK leaves 60% of the DRY fader level at 50% and 20% at 100% (about −14 dB). Zero DUCK or a muted WET fader restores the full DRY level. The WET signal and synthesis controls are unchanged. Firmware dma3 detects a pick attack on the stereo instrument before Gate and all effects, including during HOLD. It opens the processed DRY signal over six samples (0.125 ms), holds through 10 ms after detection and fades back over 20 ms. Silence from a closed Gate or a muted DRY fader remains silent.

Install both updates. Older compatible firmware can still run v16 with the older attack detector. An installed v15 on dma3 still suppresses settled DRY completely at 100%.

### Strict model evidence

[DUCK regression](../../tests/spektralmaschine_duck_compumulator.py) on Legacy and Modern, 360 MHz, FIXED8, v15 on dma2 versus v16 on dma3 build 93d282acc634. Use `--dma2-baseline` and pass the v15 file with `--before-module`. During HOLD the first 0.5 ms retained 84.3% of the reference DRY RMS for isolated hits and 76.4% on the 24.65 ms repeat at DUCK 100%. The 0.42–3 ms window retained 100%.

| Profile, DUCK 100% | CPU0 IRQ duty | CPU1 scheduled | Peak IRQ, µs | Minimum slack, µs |
|---|---:|---:|---:|---:|
| Legacy dma2 | 8.00% | 4.91% | 34.71 | 131.95 |
| Legacy dma3 | 7.73% | 4.90% | 37.90 | 128.75 |
| Modern dma2 | 8.01% | 4.91% | 33.83 | 132.84 |
| Modern dma3 | 7.73% | 4.90% | 37.89 | 128.77 |

No gaps, late blocks or worker misses. With DUCK disabled, v15 and v16 gave identical PCM on dma3. Compared with dma2 the async WET onset moved 8 frames later at zero DUCK. Modern at 100% showed another 8-frame shift relative to 0% on dma3. The aligned WET difference stayed within 4 PCM24 counts. DRY required no alignment. Check pick articulation, repeated soft notes, Gate and HOLD on hardware.

## v15 · DRY sustain shaping on 0.5.0-blefix

The module supplies a constant full-scale DUCK sideband, including while its synth is silent. The host uses its stereo-linked DRY onset detector and the DUCK control to set the gain. At 0% DRY stays at its fader level, at 50% the settled sustain is −6.02 dB, and at 100% the settled sustain is silent.

Use COMPUTE 0.5.0-blefix for this behavior. Its detected attacks open DRY over 24 samples (0.5 ms), hold through about 20 ms after onset, then close smoothly over 30 ms. The earliest part of a sharp attack can remain attenuated at high DUCK. The host applies DUCK with WET enabled and a valid wet return. Earlier FFT-capable firmware without the DRY onset detector applies the sustain depth throughout its wet return.

COMPUMULATOR strict on the released Legacy and Modern packages preserved DMA8 and bit-exact PCM at DUCK 0%. The isolated WET signal also matched v14 sample for sample. The tested repeated stroke 24.65 ms after the preceding one reopened DRY. At 100% the isolated strikes retained 30% RMS over the first 0.5 ms and returned to full DRY during the attack. The peak IRQ was 27.18 µs and the minimum deadline margin was 138.27 µs. [Timing test input](../../tests/spektralmaschine_duck_compumulator.py)

## v13 · DUCK in ENVELOPE

DUCK appears alongside ATTACK and RELEASE on the pedal and in the editor.

Starting with COMPUTE 0.5.0-mastereq-fft, the firmware briefly opens DRY on each detected guitar stroke, including repeated notes over a frozen spectrum in PEDAL HOLD. DRY reaches its fader level in about 0.5 ms. The synth envelope resumes control with a smooth 30 ms return starting about 20 ms after the stroke. The frozen spectrum keeps sounding throughout.

## v12 · Hardware FFT and DUCK

The module uses an in-place hardware real FFT2048 at the original 24 kHz analysis rate. The Hann window, onset detector, peak interpolation, 32-voice additive synthesis, spectral motion and HOLD/RETRIG/FOLLOW controls retain their original roles. The async CPU1 worker continues synthesis and polls completion on later jobs. The DUCK fader sits with DRY and WET and defaults to 0%. It follows the common amplitude envelope after attack shaping, aligned with the audible wet return. When WET is muted or the slot is bypassed, DRY returns to its normal level.

State occupies 13,292 bytes per instance. ABI 1.4 and existing stable parameters and MIDI coordinates are preserved. Installation and activation require the hardware FFT and async DUCK capabilities introduced in COMPUTE 0.5.0-alpha-fft. [SDK contract](../../sdk/llfx/README.md#hardware-real-fft2048-and-duck) · [COMPUMULATOR measurements](../../docs/evidence/SPEKTRALMASCHINE-FFT.md)

## Initial additive alpha

Experimental module for hardware audition. 32 independent sine oscillators at 24 kHz, stereo amplitude/pan motion at 375 Hz, no global pitch modulation or IFFT. Software FFT2048 on mono input at 24 kHz is sliced into 256 butterflies per 128-frame worker job. Acquisition includes 150 ms trigger wait and 85.3 ms capture, followed by FFT/peak matching and envelope attack. HOLD/RETRIG/FOLLOW; fast motion uses the same work as slow motion. CPU1 async wet, 20,880 bytes state; dry mix is host-owned. No firmware changes. Native model smoke tests do not establish actual CPU1 timing, DMA8 admission or coexistence with other wet effects. Physical audition and strict timing qualification outstanding; alpha only.

## v4: spectral portamento and motion

GLIDE 0–5000 ms applies finite, independently retargeted ramps (linear Hz) to matched audible partials without resetting oscillator phase. Existing nearest matches are preserved first; remaining partials are matched by relative frequency. All 32 partials can glide; this is not a six-note pitch detector. Zero retains the close-match/fade behaviour. MOTION and VARIATION extend to 200%; RATE extends from 5.5 to 10 Hz while preserving v3 raw values. CAPTURE now RETRIG/FOLLOW; optional native right foot HOLD is momentary and freezes the current spectrum while preserving motion. RELEASE is latched until a successful new capture; exhausted voices are invalidated, so input alone cannot reopen an old spectrum. TAILS is bypass spillover; the host clears held input on bypass. v3 packed presets and micro presets map through the legacy P/10 descriptor, preserving old coordinates including SPREAD→VARIATION; old HOLD selection maps to RETRIG. Private state 21,160 bytes. Native model and host regressions are not physical deadline qualification. No firmware changes.

## v5: RATE numeric control

RATE uses the existing physical Hz numeric-table descriptor, not a choice table. The exact v4 rate mapping (0.13–10 Hz, all 126 detents), saved coordinates, DSP and state are unchanged. The SDK adds a generic quadratic-to-linear display curve; no firmware or editor changes are needed.

## v6: responsive capture, width and tail release

Adaptive local amplitude/edge envelopes with hysteresis and 40 ms onset refractory period replace the absolute 500 ms attack lockout. Capture settling is at most 20 ms, with the latest onset queued while the existing bounded FFT is busy. FFT2048 and its 256-butterfly work budget are unchanged; this is not a 40 ms spectral response or note tracker. FOLLOW periodic capture remains 500 ms. WIDTH extends to 200, preserving old values and allowing independent hard panning; WET default is -3 dB (existing saved values retained). The host quiet timeout after bypass is 750 ms rather than 11 seconds; a small -54 dB minimum on partial motion during release avoids long exact-zero gaps before the envelope expires. Active motion is unchanged. State 21,180 bytes. No new controls, firmware or parameter packing changes. Physical timing and musical retrigger sensitivity remain to be verified.

## v7: ATOMS

ATOMS is a numeric 1–32 partial-count control, default 32. At full count the v6 audio path is unchanged. At lower counts select at most that many available spectral voices and rotate the set at RATE (0.13–10 Hz); the short gain ramps are softer at low MOTION and sharper at high MOTION. Existing oscillators retain phase and continue their original pitch tracking, GLIDE, amplitude and stereo motion. ATOMS changes amplitude selection, not pitch; GLIDE still operates on new spectrum captures. TAILS and HOLD keep their saved stable coordinates, although their worker-byte offsets shift one byte to append ATOMS before TAILS. Old stable snapshots default ATOMS to 32. State 21,328 bytes, fixed 32-voice bank, no FFT or firmware changes. Hardware deadline and musical audition outstanding.

## v8: ATOMS energy compensation and VARIATION detune

ATOMS below 32 normalizes against captured spectral energy before MOTION and RELEASE, capped at +18 dB. The compensated gain is interpolated separately per voice rather than applying an old global boost to a new selection. ATOMS=32 remains unnormalized. VARIATION retains its modulation-rate dispersion and adds slow independent drift above 100%, with a quadratic depth (±25 cents at 150%, ±100 at 200%); GLIDE and peak matching use the original undetuned frequencies. No new controls or preset layout changes. State 21,456 bytes. Physical deadline and musical audition remain outstanding.

## v9: PARTICLES and PEDAL HOLD

ATOMS becomes PARTICLES, HOLD becomes PEDAL HOLD; stable coordinates and raw parameter values remain unchanged. The actual right contact is LLFX_FOOT_UP (bit 0). In momentary hold, discard unfinished acquisitions, completely isolate the input and onset/FFT stages even before the first capture, and retain the existing synthesis/motion. Release rearms the input detector without held-input history. DRY remains host-controlled and unaffected. The current native pedal_hold descriptor accepts only 0/1 and host validation rejects a three-value descriptor. OFF/MOMENTARY/LATCH as one control is deferred until the planned firmware work; adding a persistent latch without bypass cancellation would also risk retaining CPU1 indefinitely under TAILS. No extra controls or firmware changes in this version. Same state bytes and control packing.
