# RITMIK AMP v7 verification

The reference is the published v6 from COMPUTE `ec792b605f5aef5478a0ac82d58e07f1b49113dc`. Strict COMPUMULATOR runs use the matching Modern `0.5.0-alpha-fft3` FWSC/ELF and the shipped pi32v2 images. The released module is 7,742 bytes with 648 bytes of per-instance state. The previous package was 4,174 bytes with 272 bytes of state. RITMIK submits zero CPU1 jobs. [Archived v6](../../archive/llfx/ritmik-amp/) · [Active package](../../web/modules/pedal-effects-v1/ritmik-amp.llfx)

## Timing and latency

All 15 routes were exercised in strict COMPUMULATOR on DMA8/16 and 360/396 MHz. The table shows DMA8 at 360 MHz. The single-effect case uses maximum GAIN, MASTER, PRESENCE and RESONANCE, and the same DI and impulse with BOOST at 0 and 100. CPU0 IRQ duty includes the rest of the firmware interrupt. The per-module number comes from sampled PI32 PCs during capture.

| Route | BOOST | Peak IRQ, µs | CPU0 IRQ duty | RITMIK on CPU0 |
|---|---:|---:|---:|---:|
| v7 CLEAN AMP | 100 | 33.45 | 16.53% | 12.36% |
| v7 ULTRA AMP | 0 | 54.44 | 30.44% | 26.26% |
| v7 ULTRA AMP | 100 | 55.17 | 30.87% | 26.71% |
| v7 ULTRA PREAMP | 100 | 49.85 | 27.12% | 22.98% |
| v7 ULTRA STOMP | 100 | 48.88 | 26.54% | 22.38% |

On ULTRA, PREAMP and STOMP save 3.75 and 4.33 percentage points of total IRQ duty versus AMP. BOOST 100 increases duty by 0.43 points in AMP. The high-drive path exceeds the initial 10–15% orientation. It retains the local 2× stages because of the measured alias reduction and the DMA8 margin in the tested Modern chains. The SDK size-optimized build also had a lower isolated IRQ peak than the trial speed-optimized build. The stock v6 CLEAN smoke run peaked at 21.85 µs on DMA8/360 MHz.

| Modern chain at 360 MHz | DMA | Peak IRQ, µs | Minimum slack, µs |
|---|---:|---:|---:|
| ULTRA → CAB Short | 8 | 88.15 | 78.50 |
| ULTRA → CAB Long | 8 | 91.31 | 75.36 |
| KENTAUR → ULTRA → CAB Long | 8 | 104.38 | 62.28 |
| RITMIK STOMP → ULTRA AMP | 8, MINIMAL | 82.49 | 84.17 |
| COMPUTRESSOR → ULTRA → CAB Long → CHORUS ENSEMBLE → DDLY → CATHEDRAL, duplex and MIDI | 8 | 113.92 | 52.75 |
| KENTAUR → ULTRA → CAB Long → SCHWARZLOCH, duplex and MIDI | 8, MINIMAL | 114.74 | 29.38 |

The six-effect chain used 35,292 bytes of LLFX images and 140,044 bytes of declared module state, with CAB's runtime allocations tracked separately by the firmware. The chain scenarios finished with zero DMA faults, escalation, audio diagnostics or added worker misses. The 388,096-frame automation capture selected DMA8 in MINIMAL mode and transferred 8,085 USB packets in each direction without a loss. Its peak was 71.12 µs, with USB filtering on CPU1 and zero effect jobs or reservations on that core.

All of the isolated v7 routes reached the 1,024-count detection threshold on the original COMPUMULATOR transport frame, 16 samples on DMA8 and 32 samples on DMA16, with a quarter-scale impulse. In the native host at default AMP settings, the 0.4%-FS impulse produced a nonzero sample in frame zero. The first 1,024-count sample was frame one for CRUNCH, LEAD and ULTRA. The impulse and group-delay results expose the phase shifts introduced by oversampling, ADAA and the analog filter approximations.

| AMP channel | Impulse peak v6 → v7, frames | Group delay at 3 kHz v6 → v7, frames |
|---|---:|---:|
| CLEAN | 0 → 1 | 1.84 → 1.87 |
| BREAKUP | 1 → 1 | 1.40 → 1.57 |
| CRUNCH | 1 → 4 | 1.46 → 4.56 |
| LEAD | 0 → 5 | 2.12 → 4.92 |
| ULTRA | 5 in v7 | 4.64 in v7 |

The 8- and 16-frame entries produced identical PCM and state to one another and to native C during 131,072 frames of sample-aligned automation. The loader, panel menu, mode visibility, MIDI Learn for BOOST, preset recall and the v6 reset/resave were exercised with the firmware model. CAB OPEN provided at least 7 dB of peak clearance while switching CLEAN → LEAD before the +6 dB pedal Master stage.

## Spectral and listening checks

The foldback test uses coherent 0.25-FS tones at GAIN 65 in AMP. Values are in dBc relative to each render's fundamental, excluding in-band harmonics. The reference runs the same reduced-order circuit at 384 kHz with the direct transfer and a Kaiser low-pass decimator. At 5.05 and 10.51 kHz the revised CRUNCH fundamentals stayed within 1 dB of v6. The LEAD fundamentals were stronger. At 16.32 kHz the v7 response has greater aperture loss, and LEAD/ULTRA still have detectable foldback relative to the reference.

| AMP channel | Frequency, kHz | v6 | v7 BOOST 0 | v7 BOOST 100 |
|---|---:|---:|---:|---:|
| CRUNCH | 5.05 | −13.1 | −37.1 | −37.9 |
| CRUNCH | 10.51 | −10.6 | −34.0 | −32.5 |
| LEAD | 5.05 | −9.4 | −33.9 | −32.1 |
| LEAD | 10.51 | −6.5 | −28.7 | −27.5 |
| ULTRA | 5.05 | — | −33.6 | −35.2 |
| ULTRA | 10.51 | — | −33.0 | −29.7 |
| ULTRA | 16.32 | — | −19.1 | −19.0 |

At BOOST 0 the input boost block is bit-exact and skips its filter. At 0/50/100 the measured boost was 0/5.14/9.00 dB near 785 Hz and 0/1.66/3.07 dB near 47 Hz. The pickup and low-riff renders use the recorded input levels, with separate +6 dB input stress cases. The largest raw render peak across the three DI sets was −3.10 dBFS. Dry amplifier WAVs retain their native level. The cabinet renders use the same Atlanta WAV IR and a static gain to match integrated loudness at −23 LUFS. The listening set includes LEAD versus ULTRA, all five channels at BOOST 0/50/100, PREAMP and STOMP. [Pickup DI attribution](https://github.com/resonantdsp/SwankyAmp/tree/f9b206a074b1c87ba23137d223586ab5feeaefed/verification/reference/input) · [Low riff attribution](https://github.com/alexknip-producer/pitschmaschine/blob/049b8bbcae5870d5dd74d0b66f0f1b72eda1bdb8/assets/loops/ATTRIBUTION.md)

These measurements describe the host model and the emulated Modern pedal. Physical loopback, listening against real amplifiers and comparison with Fractal, Neural DSP or Helix remain open.

## Reproduction

```sh
make ritmik-test
python3 tests/ritmik_amp_compumulator.py build/m12-modern/*-BlackBox.fwsc humbucker-plucks-strum-chord.wav build/ritmik-strict
python3 tests/ritmik_amp_calibrate.py --single-coil single-coil-plucks-strum-chord.wav \
  --humbucker humbucker-plucks-strum-chord.wav build/ritmik-listening
node tools/llfx-distribution.mjs
```

The targeted `agent_checks.py` run used package and state growth allowances of 3,600 and 384 bytes, respectively, for the RITMIK manifest only. The measured increases were 3,568 and 376 bytes. [Profile guide](../DSP-PROFILE.md)
