# SCHWARZLOCH v10

Install **Reverb → SCHWARZLOCH** from the COMPUTE editor. On the pedal, open its REV slot, turn PARA to select a control, and press PARA to edit. Requires LLFX 1.4 with UI 2. The module ID, parameter layout and presets carry over from v9. [Download the module](../../../web/modules/pedal-effects-v1/schwarzloch.llfx) · [Open the library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library)

| Mode | Sound and tuning | Decay 62 | Decay 100 |
|---|---|---:|---:|
| PLATE | Close, dense onset, short feedback lines, stronger early diffusion and narrow modulation. | 4.2 s | 8.5 s |
| HALL | Longer reflection spacing, lighter diffusion and wider stereo movement. | 8.0 s | 18.1 s |
| BLACKHOLE | Soft onset, longest lines, slower and deeper movement in both feedback rotations. | 33.1 s | 76.6 s |

Times are RT60 estimates from the −5 to −25 dB slope of the integrated stereo impulse response, filtered to 100–1000 Hz. Size 65, Damping +40%, Mod Depth 65 and Mod Rate 32. The upper frequencies decay faster.

**Size** changes reflection spacing. **Decay** controls feedback. **Damping** is bipolar: −100% emphasizes and extends high-frequency reflections, 0% (default) exactly matches v6 at Damping 0, and +100% retains the original maximum damping. The boost is in the feedback arms, with a bounded peak loop gain; at long Decay settings the shelf may shorten low-frequency decay to preserve stability. Existing v6 raw damping values are not remapped automatically; reselect Damping after updating old presets. **Mod Depth** brings two detuned voices in alongside the centre signal and varies the delay of two diffusers inside the feedback loop. **Mod Rate** sets their speed. Try HALL at Depth 85, Rate 35 and Wet −2 dB on a sustained chord. Turn Depth to zero for a stationary tank. **Pre-delay** ranges from 0 to 125 ms. At zero the return starts 64 frames (1.33 ms) earlier than v9. The full 0–125 ms setting now runs inside the effect. **Dry** sets the direct stereo level, default 0 dB. **Wet** sets the return level, including the ringing tail, default −8 dB. The stereo return receives a fixed +8 dB after tank protection and before the Wet fader. Each fader goes from mute to +6 dB.

## DSP and resource use

Each stereo input feeds a centre voice and a moving fractional-delay tap before diffusion. Two of the four tank allpasses sweep against the input voices. The other two allpasses have fixed delays. The read heads move smoothly between 32-frame control updates, with a speed limit during depth and rate edits. Two independently modulated orthogonal rotations redistribute energy in the feedback network. Different stereo projections pick up the late field. Changing Size, Mode or Pre-delay crossfades fixed read taps over 43 ms. Other controls slew independently. The peak feedback magnitude is capped at 0.9985 per pass, including the bright shelf, and a stereo-linked return limiter protects against resonant sustained notes.

The 48 kHz stereo stream feeds a 24 kHz tank through a polyphase half-band filter. Reconstructing the stereo return uses the complementary phases. In separate steady-tone tests the 16 kHz input produced 61.9 dB less wet energy than the 8 kHz input. The synchronous entry uses 64,820 bytes of state (912 fewer than v9) and an 8,052-byte package. Six power-of-two banks share one cursor. Integer taps skip the second read. Zero modulation depth keeps the input histories and phase clocks running for later edits. The feedback shelf only runs on the bright side.

CPU0 applies the SDK level law and 64-frame ramp with no added dry latency. TAILS On keeps the tank running on silence until the return stays quiet for 600 ms. This window restarts on audible output, so a long BLACKHOLE decay can ring for much longer. TAILS Off discards history on bypass.

## Using NAM and CAB IR Short

Save **NAM → CAB IR Short → SCHWARZLOCH** with **MINIMAL**. On the published Modern `0.5.0-alpha-nam4` firmware, COMPUMULATOR strict at 360 MHz selected DMA8 in PLATE, HALL and BLACKHOLE. Starting this three-effect preset directly in FIXED 8 failed admission in all three modes. The firmware estimates 4,325 timer ticks against a 3,920-tick ceiling before playback, including the 480-tick minimum for the synchronous effect. Switching to FIXED 8 after MINIMAL established the route worked. FIXED 16 also started directly. SCHWARZLOCH declares no higher DMA minimum.

| Strict scenario | Actual DMA | CPU0 IRQ mean, max across modes | Peak IRQ |
|---|---:|---:|---:|
| SCHWARZLOCH, FIXED 8 | 8 | 13.39% | 44.92 µs |
| NAM → SCHWARZLOCH, FIXED 8 | 8 | 48.51% | 108.91 µs |
| NAM → CAB IR Short → SCHWARZLOCH, MINIMAL | 8 | 57.04% | 115.12 µs |
| Same, MINIMAL to FIXED 8 during playback | 8 | 56.75% | 123.09 µs |
| Same, FIXED 16 | 16 | 73.70% | 283.04 µs |

Each capture used the 12,000-frame stereo probe after 1,500 ms warmup, with factory NAM DUAL v4 and Atlanta where applicable. Size, Decay, Mod Depth and Mod Rate started at 100, Pre-delay at 125 ms and Damping at an extreme. The tests exercised MIDI edits and scene bypass, with separate TAILS On/Off runs. The active routes had no late, overwritten or masked blocks, missing DMA frames or NAM misses. The full chain declares 154,028 bytes of instance state and loads 32,508 bytes of images, excluding host and cabinet workspace. Physical timing and listening remain open.

Build with `make schwarzloch`. Run `make schwarzloch-test` and `make schwarzloch-host-test`. With NumPy and SciPy, `python3 tests/schwarzloch.py --acoustics --baseline cb332b31871c9ffeb8c9c6fbdd8c5712dd4a0f0e` compares the v9 worker plus its level mix at zero pre-delay before transport, including parameter changes and tempo sync. Host PCM matched exactly. In separate strict HALL captures, static taps gave identical PCM at 12 and 125 ms. With modulation depth 65 at 12 ms the RMS difference was −0.19 dB (correlation 0.9988). Separate boots do not align LFO phases.

## Design references

The Dattorro C implementation (MIT) and Mutable Instruments Clouds (MIT) informed the choice of diffusion before and inside the tank. ReverbSC uses eight modulated delay lines with interpolated reads (DaisySP-LGPL, LGPL-2.1). SCHWARZLOCH uses an original four-line network to keep worker cost bounded and both input channels independent. Its DSP is distributed under GPL-3.0-only. [Dattorro C](https://github.com/johnhw/dattoro_reverb/blob/b69fb9eb505a1bb4d31158674e4b63da38fad871/reverb.c) · [Clouds](https://github.com/pichenettes/eurorack/blob/f4cfa7697095a28d292bff758beb51deb49b5a86/clouds/dsp/fx/reverb.h) · [ReverbSC](https://github.com/electro-smith/DaisySP-LGPL/blob/c89d380c62620d6fee9105c5035e081c9b7ea843/Source/Effects/reverbsc.cpp)
