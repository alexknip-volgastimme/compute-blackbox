# HARMONIK FUZZ v6

A mono drive based on Alex Knip’s four-knob pedal. The two input controls shape the spectrum and level driving an asymmetric nonlinear stage with charge memory. The output tone network precedes the wet volume control. The model omits the intermittent self-oscillation found at high FAT on the original.

| Control | Default | Range | Action |
| --- | ---: | ---: | --- |
| HARMONICS | 60 | 0–100 | Drive and high-frequency emphasis. Minimum still passes signal. |
| FAT | 50 | 0–100 | Low frequencies before clipping. Higher settings also change the attack. |
| TONE | 50 | 0–100 | Treble balance and output level. |
| VOLUME | 50 | 0–100 | Wet level. |
| DRY MIX | 0 | 0–200 | Adds each original channel after VOLUME. 100 is unity and 200 is +6.02 dB. |
| PULSE | 50 | 0–100 | Turn left for a wider, near-square wave and right for a narrower negative pulse. 50 preserves v4. |

The controls use smooth digital tapers and a 256-frame ramp. To approximate the pedal at 50/50/50/100, dial **66/35/51/100/0/50**. To hear only the delayed dry signal, set VOLUME to 0 and DRY MIX to 100. Both paths have seven frames of algorithmic latency.

## PULSE

PULSE is a digital extension. At 50 the wet path uses the original v4 coefficients. To the left, the first stage rectifies less and contributes more directly to the clipper. To the right, the input bias follows the signal faster and the pair is driven harder. Wet gain compensation leaves DRY MIX unchanged.

At 100 Hz and 147 mV peak with the reference settings above, the measured negative pulse occupies 49.3%, 39.1%, 31.4%, 22.8% and 11.7% of a cycle at PULSE 0, 25, 50, 75 and 100. The knob sets circuit behaviour. Actual width follows the note, level and charge history. Under heavy overload the pulse can widen briefly above 50 before narrowing again. The narrow end can produce more aliasing on bright signals. See the [waveforms and checks](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/harmonik/V5.md).

## Feedback and transient response at PULSE 50

The two stages still interact at 96 kHz. A quadratic estimate of the instantaneous Q2 return uses the open-loop Q1 current and the stored body charge. One corrected pass through both nonlinearities replaces the three passes in v3. Charge advances once per phase. The shifted clipper and the load retain their own memory. The changing balance between half-cycles comes from this interaction. The effect has no envelope filter or gate.

At the reference setting above, the table compares the pedal with the C model through the same UCX response. Pulse width is the fraction of a cycle below the midpoint of the two extrema after averaging six cycles at 100 Hz and 147 mV peak. The last row uses a decaying 98 / 146.83 / 196 Hz probe and gives the start of the first 20.4 ms window with a larger positive peak.

| Measurement | Pedal | v3 | v4 |
| --- | ---: | ---: | ---: |
| Negative to positive peak magnitude | 2.72× | 2.43× | 2.45× |
| Negative pulse width | 30.0% | 32.0% | 31.4% |
| Change in dominant polarity | 265 ms | 368 ms | 327 ms |

The [profiling report](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/harmonik/V4.md) compares both versions on the same recordings. On five control settings the median waveform error in the first 50 ms of each attack fell from −6.64 to −7.78 dB relative to the pedal. The overall error fell on each setting. The strong sweep and some steady pulse widths are less accurate. The first 8 ms after overload still show too much suppression. Diode types and component values remain unconfirmed.

## Cost and compatibility

COMPUMULATOR strict on Legacy 0.8.1 at 360 MHz and DMA8 measured CPU0 IRQ duty of 16.02% with v4 and 16.03% with v5 on the default SDK chord. CPU1 has no effect worker. The package is 6414 bytes and the state occupies 312 bytes. The SDK uses a 1.62 V peak reference. The SDK chord measured −1.23 dB at the module boundary with the v5 factory settings.

Version 6 lowers the factory VOLUME from 90 to 50. The existing taper gives 5.73 dB less wet output at the new factory setting. Saved presets recall their original VOLUME and DRY MIX values with the same DSP.

Version 5 retains ID `0x484B4631`, ABI, existing parameter coordinates, ranges, defaults and latency. It appends PULSE at byte 5. Earlier HARMONIK FUZZ presets load with PULSE 50. Keep [PERCOLATOR v2](../../../archive/llfx/percolator/) installed for presets using that older effect.
