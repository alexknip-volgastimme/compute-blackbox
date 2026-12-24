# HARMONIK FUZZ v3

A mono drive based on Alex Knip’s four-knob pedal. The two input controls shape the spectrum and level driving an asymmetric nonlinear stage with charge memory. The output tone network precedes the wet volume control. The model omits the intermittent self-oscillation found at high FAT on the original.

| Control | Default | Range | Action |
| --- | ---: | ---: | --- |
| HARMONICS | 60 | 0–100 | Drive and high-frequency emphasis. Minimum still passes signal. |
| FAT | 50 | 0–100 | Low frequencies before clipping. Higher settings also change the attack. |
| TONE | 50 | 0–100 | Treble balance and output level. |
| VOLUME | 90 | 0–100 | Wet level. |
| DRY MIX | 0 | 0–200 | Adds each original channel after VOLUME. 100 is unity and 200 is +6.02 dB. |

The controls use smooth digital tapers and a 256-frame ramp. To approximate the pedal at 50/50/50/100, dial **66/35/51/100/0**. To hear only the delayed dry signal, set VOLUME to 0 and DRY MIX to 100. Both paths have seven frames of algorithmic latency.

## Asymmetric pulse response

At 100 Hz and 147 mV peak with the physical controls at 50/50/50/100, the pedal produces a brief, deep negative swing and a longer positive plateau. The table uses six averaged cycles with DC removed. Width is the fraction of a period below the midpoint of the two extrema.

| Measurement | Pedal | v2 | v3 |
| --- | ---: | ---: | ---: |
| Negative to positive peak magnitude | 2.72× | 1.87× | 2.43× |
| Negative pulse width | 30.0% | 33.9% | 32.0% |
| Third harmonic relative to fundamental | −18.74 dB | −22.65 dB | −18.93 dB |

The transistor pair still uses a predictor and two fixed-point corrections per 96 kHz sample. The magnitude of the instantaneous return slope is at most 0.320. The clipper now tracks its own asymmetric charge, which shifts its operating point between edges. A second state tracks the slow component at 80 Hz. This component and both transistor charge states shape each half-cycle before the tone stack. These are effective parameters inferred from audio. The physical diode types and component values remain unconfirmed.

The [profiling report](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/harmonik/V3.md) compares v2 and v3 on the same recordings. On 195 driven 100 Hz plateaus the median absolute peak-ratio error fell from 2.94 to 1.01 dB. On the G2/D3/G3 probe the peak balance follows the pedal more closely during the attack and early decay. The late decay remains less accurate, and the change in dominant polarity is about 100 ms late on the reference setting. The pilot returns within 1 dB at 16–24 ms after the first overload burst, though the first 8 ms still show too much suppression.

The SDK uses a 1.62 V peak reference. The default SDK chord measures −1.32 dB at the module boundary. COMPUMULATOR strict on Legacy 0.8.1 at 360 MHz and DMA8 measured CPU0 IRQ duty of 3.38% with an empty chain, 15.04% with v2 and 17.87% with v3. State occupies 280 bytes.

Version 3 retains ID `0x484B4631`, ABI, parameter coordinates, ranges, defaults and latency. Loading existing HARMONIK FUZZ presets applies the revised DSP. Keep [PERCOLATOR v2](../../../archive/llfx/percolator/) installed for presets using that older effect.
