# RITMIK AMP

Install RITMIK AMP from **LLFX Library → Amp** or the Basic Pack on COMPUTE 0.4.6 or later. [Package v7](../../../web/modules/pedal-effects-v1/ritmik-amp.llfx) · [SHA-256 inventory](../../../web/modules/pedal-effects-v1/SHA256SUMS)

| CHANNEL | Voicing and circuit reference |
|---|---|
| CLEAN | Fender Twin Reverb Blackface. Early tone stack between the input and recovery triodes, stiff 6L6 output and stronger feedback. |
| BREAKUP | Fender Bassman 5F6-A. Bypassed preamp gain stages before the tapped mid-pot stack, deeper supply sag and rounder transformer response. |
| CRUNCH | Orange Rockerverb dirty channel. Three gain stages, different cathode shelves and a softer feedback loop. |
| LEAD | Soldano SLO-100 Overdrive. Gain after the input stage, asymmetric 39 kΩ cold stage, AC-coupled recovery and follower-fed tone stack. |
| ULTRA | Original Peavey 5150 Lead. Six pre-stack triodes, tighter coupling, 39 kΩ cold stage, V5A local feedback, a loaded 5150 tone stack and a stiff 6L6 output section. |

| MODE | Signal path and controls |
|---|---|
| AMP | Dynamic preamp, channel tone stack, phase inverter, push-pull power amp and electrical speaker load. MASTER drives the output section. PRESENCE and RESONANCE shape its feedback. Add CAB IR or another cabinet stage for a full mic'd sound. |
| PREAMP | Dynamic preamp with the channel tone stack. PRESENCE acts as a high shelf with a flat midpoint. Route to an effects return, an external power amp or another processor. |
| STOMP | Dynamic preamp with the active Baxandall BASS/TREBLE circuit and a 750 Hz MID bell. The three EQ knobs are flat at 50. PRESENCE has a flat midpoint. The output is scaled for another effect or amp input. |

LOW CUT sets the input high-pass corner from 20 to 250 Hz. BOOST follows it and runs before the first triode in all modes. BOOST 100 adds about 3 dB across the band and 6 dB more at 780 Hz, with Q 0.8. The control sweeps both gains together. BOOST 0 bypasses the bell after a transition of up to 8.3 ms. GAIN sets the selected channel's preamp drive, and VOLUME controls the final level. The panel and editor place BOOST next to GAIN and hide MASTER and RESONANCE outside AMP.

## Implementation

Each route uses one set of coupling, cathode, grid-current and supply histories. The common-cathode stages use a smooth asymmetric transfer. Grid conduction loads the source and charges the coupling state, followed by slower grid-leak recovery. The preamp supply envelope runs in all modes. AMP adds a phase inverter, independent push-pull transfer histories, plate and screen supply envelopes, transformer flux and an electrical impedance peak in the feedback path. The cabinet convolution remains a separate effect.

Every triode, the phase inverter and both output branches use first-order ADAA with the closed-form integral of a fifth-degree, continuously differentiable transfer. A short causal compensation restores small-signal attack between nonlinear stages. CRUNCH, LEAD and ULTRA use local 2× processing around the earliest high-drive stages, with the existing COMPUTE polyphase IIR halfband coefficients. The remaining stages run at 48 kHz. Control changes use 8-frame ticks, and channel or mode switches fade 64 frames down, reset circuit histories and fade back up over 64 frames. The module has zero transport frames and no additional audio block. Filters introduce frequency-dependent group delay. [Timing and alias measurements](../../../docs/evidence/RITMIK-AMP-v7.md)

ULTRA uses the original Peavey drawing's V1/V2/V5 lead path, the V5A AC feedback and the 47 kΩ slope/50 kΩ mid network. The post-stack effects-loop and recovery circuit is represented by line and inverter drive gains. [Peavey EVH 5150 service schematic](https://www.thetubestore.com/lib/thetubestore/schematics/Peavey/Peavey-EVH5150-Schematic.pdf)

## Updating and building

The module keeps ID `0x5254414d`, native mono 48 kHz and synchronous CPU0 operation. Version 7 uses the existing 16-byte LLFX ABI 1.4 snapshot with 12 controls and 648 bytes of DSP state. Firmware initializes v6's nine-control snapshots to the new defaults. Save the preset to store new edits. Relearn any assignments to the former STOMP switch. [Archived v6 and rebuild instructions](../../../archive/llfx/ritmik-amp/)

With the pinned JieLi toolchain run `make ritmik-test`. The test compares shipped pi32v2 instructions and native C through steady state and automation, exercises all modes and EQ corners, and compares foldback with v6. `tests/ritmik_amp_compumulator.py` exercises firmware routing, CPU/DMA and USB. `tests/ritmik_amp_calibrate.py` renders the high-rate reference and loudness-matched listening WAVs.

## Model references

- Channel voicings build on 0xFX's Fullerton Clean, Tweed Blues and Citrus Roar. [0xFX implementation](https://github.com/averagenative/0xFX/blob/5b248779c96dce6e64d0ed29cfa598014dc4d3c4/src/engine/internal/amp.c) · [MIT notice](LICENSE-0xFX.txt)
- The original RITMIK SLO work and AMPERE informed cold clipping, grid-current recovery and coupling-capacitor state. [SLO-100 circuit analysis](https://robrobinette.com/How_the_Saldano_SLO-100_Works.htm) · [AMPERE implementation](../ampere/ampere.c)
- Swanky Amp informed the supply-envelope work and supplies the pickup fixtures. [Stage implementation](https://github.com/resonantdsp/SwankyAmp/blob/f9b206a074b1c87ba23137d223586ab5feeaefed/src/dsp/stage.rs) · [DI recordings](https://github.com/resonantdsp/SwankyAmp/tree/f9b206a074b1c87ba23137d223586ab5feeaefed/verification/reference/input)
- The passive stack keeps RITMIK's loaded capacitor solver. STOMP uses the single-bass-cap Baxandall topology. [5F6-A tone stack](https://github.com/why-trv/yet-another-tonestack-calculator/blob/main/resources/schematics/tex/Bassman5F6-A.tex) · [Baxandall circuit](https://github.com/why-trv/yet-another-tonestack-calculator/blob/main/resources/schematics/tex/BaxandallActiveSingleBassCap.tex)
