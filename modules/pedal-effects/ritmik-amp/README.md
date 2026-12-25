# RITMIK AMP

RITMIK AMP is archived. Download the [v6 package](../../../archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx) and use **Library → Import LLFX / NAM** in Sound Editor. The package requires COMPUTE 0.4.6 or later. Existing installations and presets keep the same module ID.

**CHANNEL** selects one of four preamps. **STOMP** independently switches the tone stack for the selected channel. Both controls have named values on the pedal and in the web editor.

| CHANNEL | Voicing reference |
|---|---|
| CLEAN | Fender Twin Reverb, black-panel |
| BREAKUP | Fender Bassman 5F6-A |
| CRUNCH | Orange Rockerverb, dirty channel |
| LEAD | Soldano SLO-100, Overdrive channel |

GAIN sets preamp drive. BASS, MID and TREBLE control the channel’s passive three-capacitor stack. STOMP ON replaces it at the same point in the signal path with an active Baxandall circuit and a 750 Hz mid bell. Its three controls are flat at 50. PRESENCE adjusts the upper range entering power-stage saturation. VOLUME follows the power stage. LOW CUT sets the input high-pass corner in Hz, from 20 to 250.

Version 3 raises the shared input sensitivity by 6 dB. CLEAN also compensates the stock tone stack’s insertion loss and uses a shallower VOLUME taper. At the default settings with STOMP OFF, CLEAN gained 13.3 dB RMS on the single-coil DI and 13.0 dB RMS on the humbucker DI compared with version 2. The humbucker peak reached −2.7 dBFS.

LEAD places GAIN between the first two gain stages. A low shelf ahead of the second stage keeps a low E from overwhelming the following cold-biased stage. That stage models the asymmetric cutoff of the SLO’s 39 kΩ cathode circuit. AC coupling removes its DC shift before the recovery stage. The stock tone stack uses a low-impedance follower approximation and a 47 kΩ slope resistor. A fixed 4 dB output trim on LEAD leaves room for the cabinet’s resonances. It follows the power-stage model and applies to both tone stacks. Version 2 presets keep LEAD at channel index 3, with the saved Gain and Stomp settings. [SLO-100 circuit and stage analysis](https://robrobinette.com/How_the_Saldano_SLO-100_Works.htm)

One amp processes the mono input with a single filter, clipping and supply-sag history. The gain stages share one piecewise-linear saturation table and its integral. First-order antiderivative antialiasing (ADAA) is applied at the input gain stage, followed by biased gain stages, interstage coupling, bandwidth limiting and a sagging power section. CLEAN places the tone stack before the recovery stage. BREAKUP, CRUNCH and LEAD place it after the preamp.

The module runs at native 48 kHz on CPU0, in place. The current input contributes to the current output frame. The ADAA stage averages the transfer function over two successive input values and has fractional small-signal group delay. There is no queued audio block, oversampling, cabinet, IR or NAM processing. Channel and Stomp changes fade out and back in over 64 frames each way. No second amp instance runs during a switch.

Version 1 presets retain the seven knob settings. On recall the firmware derives the channel from the upper bits of the old MODE value and Stomp from its low bit. A MIDI assignment to MODE now selects the channel. Stomp can be learned independently.

## Build and verification

Use the pinned JieLi toolchain and run `make ritmik-amp` to build v6 explicitly or `make abi14-test` for the DSP, loader, preset and editor regressions. The SDK builds the image in `build/modules/pedal-effects/ritmik-amp.llfx`. ABI 1.4, ID `0x5254414d`, 272 bytes of private state. [Archived packages and checksums](../../../archive/llfx/ritmik-amp/)

The regression runs the packaged pi32v2 instructions at 8 and 16 frames and compares PCM and final state with the native C build. It covers automation, channel switching, input rails, mono summing, silence, all tone-pot corners and gain response. In the isolated first-stage test, 9 kHz at a peak drive of 3 produced 6.5 dB less folded energy relative to the fundamental with ADAA enabled. The assembled amp was also exercised with Swanky Amp’s single-coil and humbucker DI recordings at their original levels. All four channels with each Stomp setting stayed inside the PCM rails at default controls. The firmware register model restored the module from Flash at DMA8. Sustained IRQ headroom and listening comparisons with the reference amplifiers require a physical pedal.

## Model references

- 0xFX provides the Fullerton Clean, Tweed Blues and Citrus Roar starting points. RITMIK uses its own embedded gain curves and a loaded passive network solver, with the black-panel Twin and 5F6-A component choices. [0xFX amp models](https://github.com/averagenative/0xFX/blob/5b248779c96dce6e64d0ed29cfa598014dc4d3c4/src/engine/internal/amp.c) · [MIT notice](LICENSE-0xFX.txt)
- Swanky Amp informed the choice of asymmetric preamp stages and a power-supply envelope with distinct charge and recovery times. Its reference input files exercise string attacks and held chords. [Stage implementation](https://github.com/resonantdsp/SwankyAmp/blob/f9b206a074b1c87ba23137d223586ab5feeaefed/src/dsp/stage.rs) · [DI recordings](https://github.com/resonantdsp/SwankyAmp/tree/f9b206a074b1c87ba23137d223586ab5feeaefed/verification/reference/input)
- ChowDSP documents a second-order ADAA implementation with an explicit sample delay and lookup-table cache. The LLFX uses a first-order divided difference with a midpoint fallback and eight shared curve segments. [ChowDSP waveshaper](https://github.com/Chowdhury-DSP/chowdsp_utils/blob/e97b826ef3de0b0fd92b15cb2e286076f678d8b9/modules/dsp/chowdsp_waveshapers/Waveshapers/chowdsp_ADAAWaveshaper.h)
- The Stomp circuit uses the single-bass-cap active Baxandall topology. [Circuit diagram](https://github.com/why-trv/yet-another-tonestack-calculator/blob/main/resources/schematics/tex/BaxandallActiveSingleBassCap.tex) · [Bassman 5F6-A circuit](https://github.com/why-trv/yet-another-tonestack-calculator/blob/main/resources/schematics/tex/Bassman5F6-A.tex)
