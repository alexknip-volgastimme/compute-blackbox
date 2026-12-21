# MUFF PRO v6

Alex Knip's modified Sovtek Big Muff uses 2N5088 transistors, a RAT-style low-pass control and a smaller coupling capacitor before Sustain. This [CPU0 model](muff-pro-6.c) uses measured responses from that pedal. Its ID is `0x4d554636`. The [previous implementation](../../archive/llfx/muff-pro) is archived separately.

| Panel | Default | Action |
|---|---:|---|
| SUSTAIN | 50 | Drive into the two interacting feedback clippers |
| TONE | 50 | Clockwise is brighter in both modes |
| VOLUME | 70 | Processed level only, silent at zero |
| MORE → FILTER | PRO | Measured filter or Sovtek tone stack |
| MORE → LOW CUT | PRO | Reduced or stock coupling capacitance |
| MORE → DRY MIX | 0 | Add stereo input at unity at 100 and +6.02 dB at 200 |

Both switches are independent. Changes ramp for 256 frames, with both tone paths running to preserve their capacitor states. The dry path uses the same seven-frame delay and interpolation design as [Tommy OD](tommy-od/tommy-od.c). The mono distortion path runs at 96 kHz. At a 48 kHz host rate the declared latency is 0.146 ms.

## Calibration

Session 01 used a direct loop and 44 twenty-second blocks at 48 kHz with 24-bit returns. The loop gain at 1 kHz was −0.424 dB, estimated DAC 4.662 V peak/FS using the nominal UCX Inst reference of 4.896 V peak/FS. The [Black Box scale](../../sdk/llfx/GAIN-STAGING.md) is 1.62 V peak/FS. The loop gave a zero-sample integer offset. The recorded pedal peaked at −10.65 dBFS. The additional recorded tails were outside the analysis windows. M26 and M38 repeated M01 within +0.08 and −0.16 dB on the first probe section.

A reduced asymmetric input stage drives two nonlinear stages with independent charge memory. The coefficients are effective fits. They do not measure transistor operating points. Least squares used sweeps, level steps, intermodulation, recovery and coherent quiet tones. Sustain settings 0, 5 and 10 had nearly identical response. The digital curve distributes roughly 35 dB of drive across the whole range. On the physical volume sweep, M33 at 10 was down at the leakage floor like M35 at zero. M34 at 5 was audible in the data. M33 and the mute check M35 are excluded from waveform scores. The digital output taper is smooth and monotone.

At minimum Tone the fitted transfer relative to fully open has a pole near 532 Hz. The higher settings retain a progressively larger high-frequency shelf. A second low-frequency shelf models the change in loading. Physical 50/50/100 corresponds approximately to digital 66/71/100. The digital defaults give −0.84 dB gain and −14.44 dBFS peak on the SDK nominal chord measured at the LLFX boundary.

## Independent options

Only PRO/PRO was measured. For MUFF the reference is the Civil War / Red Army column of the [Big Muff versions table](https://docs.google.com/spreadsheets/d/1w3P91n2c6XolAe49RRIlzV8doR-R-MnS5foYAaRC8VA/edit) with the [Halo schematic, page 7](https://aionfx.com/app/files/docs/halo_documentation.pdf#page=7). R19/C11 are 20 kΩ and 10 nF, C10/R18 are 3.9 nF and 22 kΩ. The two-node solution includes the 100 kΩ Tone pot and assumes a high impedance at the wiper. Kit Rae C4 corresponds to Halo C3, 100 nF. The smaller value on this particular pedal is tentatively 10 nF. LOW CUT in MUFF scales both charging terms at that node by 0.1 before clipping. Neither option replaces the rest of the measured pedal with a stock circuit.

## Validation

Physical settings were mapped through the measured control sweeps before testing the held-out blocks. All six use a different excitation from the fit, including a reverse sweep, 315 Hz level steps and decaying chords. No per-block normalization, polarity changes or lag search. The host renders use the loop calibration, a common 4.7 Hz interface high-pass, half-sample converter delay and removal of the seven-frame LLFX delay. The windows are 0.40–5.74 and 6.00–11.72 s from each probe start. Level is model RMS relative to return RMS. Error is 20 log10 of RMS difference divided by return RMS.

| Block | Physical S/T/V | Digital S/T/V | Level, dB | Error, dB | Correlation |
|---|---|---|---:|---:|---:|
| M39 | 50/50/100 | 66/71/100 | +0.31 | −13.90 | 0.981 |
| M40 | 15/85/65 | 16/91/66 | +2.27 | −7.99 | 0.973 |
| M41 | 35/30/85 | 52/43/88 | +1.58 | −10.71 | 0.981 |
| M42 | 65/70/45 | 72/80/46 | +1.14 | −12.12 | 0.982 |
| M43 | 85/15/75 | 84/28/73 | +0.16 | −13.59 | 0.979 |
| M44 | 95/95/95 | 88/98/97 | +0.18 | −10.03 | 0.952 |

Median absolute level error was 0.11 dB on 34 fit blocks and 0.72 dB on six independent blocks. Median relative error on the independent set was −11.42 dB. The largest level error was near the dead region of the physical Sustain pot. Extreme drive and bright settings expose the limitations of 2× oversampling. At Tone and Sustain 100, a 0.32 V peak 997 Hz sine produced −34 dBc of non-harmonic power, rising to −22.7 dBc at 3011 Hz. This one-second coherent FFT after one second of settling includes aliasing and any other non-harmonic residual. Final listening on Black Box remains open.

## Execution

Build with `make build/modules/pedal-effects/muff-pro-6.llfx`. The PI32 checks in [pedal_effects.py](../../tests/pedal_effects.py) compare against host C in 8- and 16-frame blocks and exercise the switches, dry delay, level endpoints and decay.

The optimized v6 processes both 96 kHz samples at each stage before moving to the next stage. It reuses tone coefficients within a block while controls are stationary and skips stereo addition at zero dry level. The seven-frame dry buffer keeps recording. Package size fell from 3352 to 3332 bytes. The 260-byte state, ID, version, controls and latency are unchanged. To replace an installed v6, choose **Reinstall** in the module details.

Strict COMPUMULATOR measurements compare the first v6 (`1c66482`) with this build on COMPUTE 0.7.4 at 360 MHz. Each run has one effect. DMA 8 uses 24,576 frames of the [nominal chord](../../tests/gain_staging.py). DMA 16 uses the 12,000-frame default probe from `python3 tools/agent_checks.py --dsp --paths modules/pedal-effects/muff-pro-6.c`. Each row uses the same input and firmware on both sides.

| Profile and controls | DMA | CPU0 IRQ duty, before → after | Peak IRQ, µs | PCM |
|---|---:|---:|---:|---|
| Legacy and Modern, defaults | 8 | 14.37% → 12.82% | 35.34 → 29.95 | Identical |
| Legacy, Sustain 100, MUFF/MUFF, Dry Mix 50 | 8 | 14.37% → 13.04% | 35.34 → 30.32 | Identical |
| Legacy, defaults | 16 | 12.70% → 11.16% | 51.37 → 49.56 | Identical |

With defaults at DMA 8, CPU1 scheduled time changed from 1.99% to 1.97% and minimum slack increased from 131.32 to 136.71 µs. Legacy MINIMAL settled at 8. No late, overwritten or masked blocks or DMA gaps were reported.

A separate Legacy DMA 8 run changed all six fields over MIDI and toggled scene bypass. Minimum slack increased from 116.11 to 119.37 µs. The complete renders differ because the firmware applied three changes one block later and disabled the scene 240 frames earlier. Replaying each observed control schedule at matching block boundaries through both PI32 images gave identical output and state. A further 20,000 randomized stereo blocks across DMA 8 and 16, including full bus headroom, matched byte for byte. These are emulator and PI32 model results. Black Box listening remains open.
