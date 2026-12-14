# SCHWARZLOCH v7

Install **Reverb → SCHWARZLOCH** from the COMPUTE editor. On the pedal, open its REV slot, turn PARA to select a control, and press PARA to edit. Requires wet-capable LLFX 1.4 firmware, starting with `m8-tails-01`. [Download the module](../../../web/modules/pedal-effects-v1/schwarzloch.llfx) · [Open the library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library)

| Mode | Sound and tuning | Decay 62 | Decay 100 |
|---|---|---:|---:|
| PLATE | Close, dense onset, short feedback lines, stronger early diffusion and narrow modulation. | 4.2 s | 8.5 s |
| HALL | Longer reflection spacing, lighter diffusion and wider stereo movement. | 8.0 s | 18.1 s |
| BLACKHOLE | Soft onset, longest lines, slower and deeper movement in both feedback rotations. | 33.1 s | 76.6 s |

Times are RT60 estimates from the −5 to −25 dB slope of the integrated stereo impulse response, filtered to 100–1000 Hz. Size 65, Damping +40%, Mod Depth 65 and Mod Rate 32. The upper frequencies decay faster.

**Size** changes reflection spacing. **Decay** controls feedback. **Damping** is bipolar: −100% emphasizes and extends high-frequency reflections, 0% (default) exactly matches v6 at Damping 0, and +100% retains the original maximum damping. The boost is in the feedback arms, with a bounded peak loop gain; at long Decay settings the shelf may shorten low-frequency decay to preserve stability. Existing v6 raw damping values are not remapped automatically; reselect Damping after updating old presets. **Mod Depth** brings two detuned voices in alongside the centre signal and varies the delay of two diffusers inside the feedback loop. **Mod Rate** sets their speed. Try HALL at Depth 85, Rate 35 and Wet −2 dB on a sustained chord. Turn Depth to zero for a stationary tank. **Pre-delay** ranges from 0 to 125 ms. The minimum wet transport is 1.33 ms. **Dry** sets the direct stereo level, default 0 dB. **Wet** sets the return level, including the ringing tail, default −8 dB. The stereo return receives a fixed +8 dB after tank protection and before the Wet fader. Each fader goes from mute to +6 dB.

## DSP and resource use

Each stereo input feeds a centre voice and a moving fractional-delay tap before diffusion. Two of the four tank allpasses sweep against the input voices. The other two allpasses have fixed delays. The read heads move smoothly between worker blocks, with a speed limit during depth and rate edits. Two independently modulated orthogonal rotations redistribute energy in the feedback network. Different stereo projections pick up the late field. Changing Size, Mode or Pre-delay crossfades fixed read taps over 43 ms. Other controls slew independently. The peak feedback magnitude is capped at 0.9985 per pass, including the bright shelf, and a stereo-linked return limiter protects against resonant sustained notes.

The 48 kHz stereo stream feeds a 24 kHz tank through a polyphase half-band filter. Reconstructing the stereo return uses the complementary phases. In separate steady-tone tests the 16 kHz input produced 61.9 dB less wet energy than the 8 kHz input. Memory is 65,732 bytes per instance, including floating-point delay storage. Each CPU1 job processes 32 input frames in place. A missed job invalidates taps through their age and clears only scalar history.

The M8 register-model test exercises panel edits, Flash preset recall, spillover and CPU1 misses. It also runs KENTAUR → RITMIK LEAD → long CAB IR → SCHWARZLOCH with full-duplex 48 kHz USB Audio at DMA8 and DMA16. The host supports one active or ringing wet LLFX. Recalls can reuse the same instance or let it ring into an empty wet lane. A different wet instance must wait for the lane to become free. Preset Flash access uses the firmware's normal audio fade.

The v6 packaged pi32v2 entry peaked at 11,826 instructions per 32 frames with fixed controls and 13,037 during automation on the test signal. These are instruction counts. CPU0 uses the firmware's standard asynchronous send/return. The loader budgets 5 and 10 µs at DMA8 and DMA16 respectively. AC791N IRQ and worker wall-time peaks require hardware measurement.

Build with `make schwarzloch`. Run `make schwarzloch-test schwarzloch-host-test` with the pinned JieLi toolchain. For the acoustic measurements run `python3 tests/schwarzloch.py --acoustics` with NumPy and SciPy.

## Design references

The Dattorro C implementation (MIT) and Mutable Instruments Clouds (MIT) informed the choice of diffusion before and inside the tank. ReverbSC uses eight modulated delay lines with interpolated reads (DaisySP-LGPL, LGPL-2.1). SCHWARZLOCH uses an original four-line network to keep worker cost bounded and both input channels independent. Its DSP is distributed under GPL-3.0-only. [Dattorro C](https://github.com/johnhw/dattoro_reverb/blob/b69fb9eb505a1bb4d31158674e4b63da38fad871/reverb.c) · [Clouds](https://github.com/pichenettes/eurorack/blob/f4cfa7697095a28d292bff758beb51deb49b5a86/clouds/dsp/fx/reverb.h) · [ReverbSC](https://github.com/electro-smith/DaisySP-LGPL/blob/c89d380c62620d6fee9105c5035e081c9b7ea843/Source/Effects/reverbsc.cpp)
