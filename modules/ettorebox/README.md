# EttoreBox LLFX

49 independently installable effects at 48 kHz. Each manifest and C entry builds one package with the COMPUTE LLFX SDK. Run `make ettorebox` and `make ettorebox-test` with the JieLi toolchain configured.

## Source and catalogue

The ports use `engine/px_dsp.c` with `PX_OWN_FX=1`, the parameters in `px_dsp.h`, the fitted level calibrations in `px_trim.h`, and the pedal math in `firmware/px_math.c`. EttoreBox is built by steponme82 on OpenPocket by isod89 and contributors. The engine retains its GPL-3.0-or-later notice, and the packaged combination uses GPL-3.0-only. The GPL text is in the repository LICENSE. Upstream credits the circuit references to ElectroSmash, Electric Druid, R.G. Keen / GEOFEX, Rob Robinette and Duncan's Tone Stack Calculator. [Pinned EttoreBox source](https://github.com/steponme82/ettorebox/tree/510f765ccc87809f6457d7df11ffeaa6cb87b028) · [Upstream credits](https://github.com/steponme82/ettorebox/blob/510f765ccc87809f6457d7df11ffeaa6cb87b028/NOTICE.md)

| Category | New modules |
| --- | --- |
| Dynamics | STUDIO, OPTO LA-2, SLOW SWELL |
| Pitch | DETUNE, LOW OCTAVE |
| SFX | ENVELOPE WAH, AUTO WAH, BITCRUSHER, SLICER, LO-FI RADIO, SQUARE SYNTH, WAH |
| Synth | ORGAN, STRINGS, CHOIR, MONO SYNTH, PWM SYNTH, BASS SYNTH, 12-STRING, ACOUSTIC, SITAR, BARITONE, PAD, TAPE FLUTE, EPIANO |
| Modulation | OPTO TREMOLO, BIAS TREMOLO, HARMONIC TREM, ROTARY, VIBRATO |
| Delay | ANALOG BBD, MEMORY MAN, TAPE EP-3, SPACE ECHO, LO-FI, DUAL TAP |
| Drive | TS9, M77 OD, SWEDE HM-2, TREBLE BOOST |
| Amp (archived) | TWIN, AC15 TB, JCM900, JCM2000, MARK IV, SHIRLEY, PRO MOD, 5150 |
| EQ | 5 BAND (100 Hz and 6 kHz shelves, three Q=1 peaks) |

COMPUTE already covers [OCTAVER](../pedal-effects/OCTAVER.md), Squash, POLYOCTAVE, Whammy (POLYPITCH), Harmony (POLYHARM), Church Organ, CE Chorus, Dimension, Phase 90, Small Stone, Uni-Vibe, Digital and Reverse Delay, and the eight reverbs. KENTAUR covers Klon. CAB OPEN and CAB IR cover the cabs, Graphic 5 and Studio EQ cover GEQ and parametric filtering, and Smart Gate provides gating. NAM is a separate project. The drawbar ORGAN has keyed percussion and a click and is separate from CHURCH ORGAN. MISTRESS is available as a native COMPUTE modulation effect.

The eight amp packages are retained in [archive/llfx/legacy-amps](../../archive/llfx/legacy-amps). They are no longer in the active LLFX Library. The sources and build targets remain available.

## Execution

* The direct effects process one mono signal per frame. Separate dry mixes retain the input channels. ROTARY generates the original stereo side tap.
* Each amp has a final Volume trim. At 50 the original calibration is retained, 0 mutes the output and 100 provides roughly +6 dB. M77 OD uses its existing Level to trim the combined clean and overdriven signal.
* All six delays use the existing CPU1 wet lane with a mono 24 kHz feedback ring and stereo return. Audible taps compensate the two 32-frame transport blocks. Feedback uses the full delay. Firmware m8-wet-01 applies independent Dry and Wet levels from mute to +6 dB. Defaults are 0 dB dry and −12 dB wet. Tails defaults to On. Off cuts the return on bypass. The host's existing one-wet-worker limit applies.
* SLOW SWELL declares its 127-frame lookahead. Fitted amps and drives retain the donor's 4× half-band filtering around the nonlinear stages.
* Grain correlation and the MONO SYNTH / TAPE FLUTE YIN estimator run incrementally across DMA calls. An estimate uses a fixed input window and is delivered within 116 samples (2.42 ms) of its boundary. This scheduling can change oscillator phase and the alignment selected on transients.
* In PAD, the UP press captures or replaces the held chord and DOWN releases it. Capture normalization runs incrementally while the slice is available to play.
* LOW OCTAVE mixes its sub voice at the module's position in the chain. EttoreBox's GTR+BASS output and its separate post-chain bass bus are firmware routing features. WAH position and AUTO WAH center use the module controls.

EPIANO ports the later EttoreBox RHODES model. [Algorithm and source revision](EPIANO.md).
