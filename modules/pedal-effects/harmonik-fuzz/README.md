# HARMONIK FUZZ v2

A mono drive based on Alex Knip’s four-knob pedal. The two input controls shape the spectrum and level driving an asymmetric nonlinear stage with charge memory. The output tone network precedes the wet volume control. The model omits the intermittent self-oscillation found at high FAT on the original.

| Control | Default | Range | Action |
| --- | ---: | ---: | --- |
| HARMONICS | 60 | 0–100 | Drive and high-frequency emphasis. Minimum still passes signal. |
| FAT | 50 | 0–100 | Low frequencies before clipping. Higher settings also change the attack. |
| TONE | 50 | 0–100 | Treble balance and output level. |
| VOLUME | 90 | 0–100 | Wet level. |
| DRY MIX | 0 | 0–200 | Adds each original channel after VOLUME. 100 is unity and 200 is +6.02 dB. |

The controls use smooth digital tapers and a 256-frame ramp. To approximate the pedal at 50/50/50/100, dial **66/35/51/100/0**. To hear only the delayed dry signal, set VOLUME to 0 and DRY MIX to 100. Both paths have seven frames of algorithmic latency.

## Coupled stage in v2

The two saturating transfer functions approximate changes in transistor currents around the bias point. Q2 feeds back to Q1 within the same 96 kHz sample. Each step uses a predictor and two fixed-point corrections before the charge states advance. The instantaneous slope is bounded by 0.255 in magnitude. The delayed paths include a regenerative low-pass return and asymmetric charging. These are effective parameters inferred from the audio. The individual device types and component values remain unconfirmed.

The [profiling results and reproduction commands](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/harmonik/V2.md) compare v1 and v2 on the same recordings. On five control probes the median correlation rose from 0.923 to 0.939. After the first overload burst, recovery to within 1 dB moved from 24–32 ms to 16–24 ms, matching the measured window. The first 8 ms still show too much suppression. On two control probes the model is 4–5 dB quieter than the pedal at the planned volume.

The module uses the SDK’s 1.62 V peak reference. The default SDK chord measures −0.72 dB at the module boundary. COMPUMULATOR strict on Legacy 0.7.4 at 360 MHz and DMA8 measured CPU0 IRQ duty of 15.01% with the module and 3.46% for the empty chain. State occupies 272 bytes.

Version 2 retains ID `0x484B4631`, the five parameter coordinates, ranges, defaults, and latency of v1. The updated DSP changes the sound of existing HARMONIK FUZZ presets. Keep [PERCOLATOR v2](../../../archive/llfx/percolator/) installed for presets using that older effect.
