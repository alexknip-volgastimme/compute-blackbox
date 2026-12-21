# HARMONIK FUZZ v1

A mono drive based on Alex Knip’s four-knob pedal. The two input controls shape the spectrum and level driving an asymmetric nonlinear stage with charge memory. The output tone network precedes the wet volume control. The model omits the intermittent self-oscillation found at high FAT on the original.

| Control | Default | Range | Action |
| --- | ---: | ---: | --- |
| HARMONICS | 60 | 0–100 | Drive and high-frequency emphasis. Minimum still passes signal. |
| FAT | 50 | 0–100 | Low frequencies before clipping. Higher settings also change the attack. |
| TONE | 50 | 0–100 | Treble balance and output level. |
| VOLUME | 90 | 0–100 | Wet level. |
| DRY MIX | 0 | 0–200 | Adds each original channel after VOLUME. 100 is unity and 200 is +6.02 dB. |

The controls use smooth digital tapers and a 256-frame ramp. To approximate the pedal at 50/50/50/100, dial **66/35/51/100/0**. To hear only the delayed dry signal, set VOLUME to 0 and DRY MIX to 100. Both paths have seven frames of algorithmic latency.

The module uses the SDK’s 1.62 V peak reference and a 96 kHz nonlinear core. The nominal chord at default settings measures −0.73 dB at the module boundary. COMPUMULATOR strict with Legacy 0.7.4 at 360 MHz and DMA8 measured CPU0 IRQ duty of 11.69% with the module and 3.46% for the empty chain. State occupies 268 bytes.

The [profiling report and fit exporter](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/harmonik/README.md) document calibration, fit.h, control positions and limitations. The five control probes gave a median correlation of 0.923. The largest level discrepancy was −4.97 dB. Weak signals at minimum drive and aliasing at high frequencies remain limitations.

The module has its own ID `0x484B4631`. Keep [PERCOLATOR v2](../../../archive/llfx/percolator/) installed for existing presets.
