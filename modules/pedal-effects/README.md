# COMPUTE LLFX — pedal effects

This source collection contains native 48 kHz effects, including circuit-inspired amplifiers, drives, dynamics and modulation, pitch and sequencing, glitch/granular processing, reverbs and formant synthesis. Install compatible packages through the [editor's LLFX library](https://alexknip-producer.github.io/compute-blackbox/editor.html#library). Check a module to install or update it, then add it to the desired chain. See the [complete current catalog](../../web/modules/catalog.json), [compiled packages](../../web/modules/pedal-effects-v1/) and [LLFX SDK](../../sdk/llfx/README.md). Additional adapted effects live in [EttoreBox](../ettorebox/). The current delays and reverbs require firmware supporting tails; newer modules require their respective host features.

| Effect | Controls |
|---|---|
| [RITMIK AMP](ritmik-amp/README.md) | Four channels with stock or Stomp tone stacks, gain, bass, mid, treble, presence, volume and input low cut. |
| [PITSCHMASCHINE](pitschmaschine/) | Poly/classic pitch shifting, Static/Sequence/Alternate, editable 16-step micro presets, retrigger and momentary gliss. |
| STUTTER | Tempo/free-rate amplitude stutter with attack and tap retrigger. |
| STIMMASCHINE | External-input VS-6-inspired formant tract with TALK and shift modulation. |
| [GLITSCHMASCHINE](glitschmaschine/README.md) | Momentary, latched or automatic stereo stutter with independent Grain and Frame, preset tempo, destructive repeats and live bitcrushing. |
| CE Chorus | Rate, depth, mix |
| Dimension | Four original modes, mix |
| Phase 90 | Speed, depth |
| Small Stone | Rate, color (feedback), depth |
| Uni-Vibe | Speed, intensity, mix |
| Squash | Sustain, attack, level. One detector and gain stage process the mono sum. |
| Muff Pro | Sustain, filter, level, parallel mix. The 54.3 Green Russian Muff circuit retains both diode stages, the RAT output filter and 4× oversampling. |
| [Triangle Muff](../../web/modules/pedal-effects-v1/triangle-muff.llfx) | Sustain, tone, volume. Triangle Standard fuzz with two silicon feedback clippers and the loaded 100 kΩ bass/treble pot. |
| Reverse Delay | Time (250–1000 ms), feedback, dry and wet. One 24 kHz line reads each window backwards and feeds the stereo side tap. It uses 97,180 bytes of the shared 248 KiB state arena. |
| Poly Pitch | The pitchmaschine-v44 Whammy controls. SHIFT 0/25/50/75/100 corresponds to −24/−12/0/+12/+24 semitones. MIX blends dry and shifted sound. GLIDE slews the ratio over 3–603 ms. |
| Poly Octave | DRY, OCT −1 and OCT +1 independently mix the original and both shifted voices. |
| [Church Organ](../../web/modules/pedal-effects-v1/church-organ.llfx) | Pipe organ with independent 16′, 8′, 4′ and 2′ stops and DRY. The stops sound at −12, 0, +12 and +24 semitones. The wet path retains the 60 ms attack, 450 ms release and 0.4 Hz celeste. |
| [POLYHARM](polyharm/README.md) | Pitschmaschine HARMONY. Two interval voices and dry, fixed SOLA for chords, or YIN tracking in eight scales. |
| [NEBELMASCHINE](nebelmaschine/) | Eight independently panned grains, scale and pitch spread, frozen scan, motion, glide and straight, triplet or dotted tempo divisions. LCD name NEBEL. |
| [SCHWARZLOCH](schwarzloch/) | Stereo Plate, Hall and Blackhole with detuned input voices and modulated tank diffusers. Size, decay, damping, modulation depth and rate, pre-delay, dry and wet. |
| Room, Hall, Cathedral, Ambient | Each has its own eight-line feedback network tuning, modulation and decay. Controls are decay, tone, dry and wet. |
| Plate | Dattorro cross-coupled plate. Decay, tone, dry and wet. |
| Spring | Dispersive spring tank. Decay, tone, drip, dry and wet. |
| Shimmer | Octave-up feedback. Decay, tone, shimmer, dry and wet. |
| Gated | Gated tail. Hold, tone, dry and wet. |

All delays and reverbs expose Tails on the pedal and in the editor. On is the default. Bypass stops the send and lets the captured signal decay. Off discards the history. Reverse Delay renders its spillover on CPU0 and can run alongside a CPU1 reverb.

The synchronous modules process the current 8 or 16 stereo frames and retain per-instance history. The grain shifters read one mono history and spread the overlap search across samples. Wet grain delay varies with the read heads and alignment. Poly Pitch declares 765 frames for the fully wet default at unison. Poly Octave and POLYHARM have an immediate dry path.

The fixed SOLA pitch shifters run one pass per voice over the available frames. The original 44.1 kHz grain durations and glide times are scaled to 48 kHz, which processes 8.84% more samples per second. The 512-offset SOLA search still uses a 64-sample correlation window and the same coarse and fine strides. Splitting candidates across frames bounds the search to 24 sample pairs per voice per frame. `make pitch-test` exercises the warmed modules and KENTAUR → RITMIK LEAD → CAB OPEN → POLY PITCH through all five DMA sizes. The PI32 model counts instructions. TIMER4 on the pedal measures deadlines and includes interrupt and memory timing in the live graph.


KENTAUR, RITMIK AMP, both Muffs, MISTRESS, SQUASH, the three pitch modules, Church Organ and CAB OPEN feed their mono circuit with (L+R)/2. A fully wet mono circuit sends its result to both outputs. The three pitch modules mix the dry signal in mono and send the result to both outputs. The other modules with a separate dry or Mix control retain the input channels in the dry portion. CE Chorus, Dimension, Phase 90, Small Stone and Uni-Vibe retain the donor's stereo modulation. GLITSCHMASCHINE captures stereo material. Digital and Reverse Delay use one feedback line and the Pitschmaschine stereo return, with a 273-frame side tap at 48 kHz. The stereo side cancels when summed to mono.

Each reverb runs a 24 kHz tank on CPU1 with the SDK's smallest worker job (32 full-rate frames). CPU0 applies Dry immediately and adds the stereo return at the Wet level two jobs later. The port subtracts those 64 frames from available pre-delay. Spring and Plate use the full 1.33 ms transport on their wet signal. CPU1 wet work is subject to the firmware's worker-admission limits; active or ringing effects compete with other CPU1 clients. See the build-specific scheduler evidence. A dropped job invalidates histories without clearing the audio rings in the callback.

## Stereo utility

[STEREOTOOL](stereotool/README.md) provides input gain, width, cosine balance, orthonormal M/S and independent output polarity.

## Equalizers

The four EQ modules use 48 kHz stereo and report zero frames of added latency. Gain and Volume run from −12 to +12 dB in 1 dB steps. Adjustable frequencies span 20 Hz–20 kHz in 10 Hz steps, and peak Q spans 0.4–6.0 in steps of 0.1. Both graphics use fixed Q 1.4. The panel shows the signed gain and Q values. The web editor presents each gain as a slider.

The peaking and shelf responses use two integrators per channel for accuracy at low frequencies. A band with matching input and channel histories filters once. A flat band drops out of the cascade. With every band flat and Volume at 0 dB, the module passes PCM through bit for bit. Editing a band crossfades its previous and new responses over 256 frames (5.33 ms). Further edits during a transition are coalesced to the latest setting. Volume uses a separate ramp of the same duration. Processing uses the caller's DMA buffer in place. Run `make equalizers-test` to build the four packages and verify the packaged code. [EQ sources and manifests](eq/)

## Cabinets

CAB IR convolves the mono sum with an installed 48 kHz impulse. Long enables the CPU1 tail. [Controls and IR library](cab-ir/)

CAB OPEN provides six OpenPocket speaker models plus DI, with Body, Bright, Mic and Volume controls on CPU0. [CAB-OPEN.llfx](../../web/modules/pedal-effects-v1/CAB-OPEN.llfx) · [DSP and controls](cab-open/)

## Build and verify

With the pinned JieLi toolchain installed, run `make pedal-effects-test`. Packages appear under `build/modules/pedal-effects/`. Each JSON manifest and its matching C entry can also be built individually with the SDK.

The tests execute the packaged pi32v2 instructions and compare them with a host build under changing controls. They compare synchronous output and final state at DMA8 and DMA16, check both two-octave pitch extremes on a two-note input, verify that Reverse Delay plays pulses in reverse order, and exercise reverb tails and discontinuity resets. MINIMAL selects the DMA size for the complete graph. Sustained CPU headroom and listening checks require a physical pedal.

### Orange Squeezer

ORANGE SQUEEZER (panel name ORANGE SQZR) models the 82 kΩ/JFET input divider, AC coupling, 23× amplifier and asymmetric +3/−4.2 V swing. A positive half-wave detector drives the shunt conductance with nominal 6 ms charge and 200 ms discharge. Comp 50 sets unity detector sensitivity under the model assumption of 1 V peak at digital full scale. Original units vary with JFET bias and germanium leakage. Volume trims the mono wet return. Dry Level mixes each input channel independently. [DryBell circuit analysis](https://drybell.com/wp-content/uploads/2024/11/orange-squeezer-circuit-description-DM1044-written-by-drybell.pdf)

### PERCOLATOR

The buffered HARMONICS control feeds a reduced model of the stock HP-1 complementary 2N404A/2N3565 pair. BIAS changes the collector headroom. The germanium clipper includes the unequal shunt resistance. SI and LED use progressively higher symmetric knees, and OFF leaves the transistor stages active. LOW CUT bypasses at zero and rises to 640 Hz. TONE reduces the series resistance of the RAT-style 3.3 nF low-pass as it turns clockwise. VOLUME trims only the wet path. DRY LEVEL retains the two original input channels. [Stock schematic, page 6](https://aionfx.com/app/files/docs/particle_documentation.pdf)

### AMPERE DISTORTION

AMPERE follows the supplied Ampere Distortion v4 schematic at 9 V. The first 2N5089 uses the nominal 7.2 kΩ emitter resistor and 2.2 MΩ collector-to-base feedback. The Bass rheostat bypasses the 2.2 nF capacitor and the upper Gain segment. The model solves that parallel network, the lower Gain segment and its 10 kΩ foot resistor against the varying input load of the Darlington. The 22 nF C8 integrates the signed base-port current. The asymmetric T1 transfer includes forward conduction through the collector-to-base 1N914 and positive-drive saturation. The passive Tone network includes C1, C5 and the input load of the final emitter-degenerated 2N5089.

BIAS adjusts the relative swing of the Darlington saturation and feedback diode branches. At 50 the transfer matches v1. The v2 wet trim is 0.8× across the Volume range. Dry Level remains independent.

Calibration is internal to `ampere/ampere.c`. The pot positions use linear resistance interpolation because the drawing omits tapers. Input voltage, output conversion, transistor headrooms and the reduced T1 base/diode characteristic are nominal engineering estimates. The output pot is modeled with a high-impedance external load. The wet signal is polarity-aligned before parallel mixing and the sum retains the int32 headroom of the LLFX entry.

### Tommy Overdrive

TOMMY uses the Timmy non-inverting gain stage with the stock 3.3 kΩ ground-leg resistor, 39 nF capacitor and parallel 50 kΩ/1 µF series branch. Bass zero selects the stock maximum-resistance setting. Increasing Bass progressively brings the 1 µF capacitor into the gain network. The Gain pot and 100 pF local feedback capacitor act in parallel with the selected clipping devices. Stock and Asym use two or one series silicon junctions per polarity. MOSFET approximates opposed, body-diode-isolated 2N7000 channels with a higher knee and increasing conductance. Device thresholds and JRC4558 output swing on 9 V are nominal.

The post-drive treble control uses 1–51 kΩ into 10 nF, followed by the second amplifier with its 10 kΩ / 2.2 nF feedback network. The processed output has a fixed −12 dB trim. Both amplifier stages are non-inverting. Dry Mix adds the original two input channels after wet volume, using the LLFX int32 headroom. [Termina schematic, page 6](https://aionfx.com/app/files/docs/termina_documentation.pdf)

### STIMMASCHINE

External-input VS-6 formant tract with three moving resonators, two fixed
resonators and fourteen vowel targets. TALK holds A when off. An attack starts A to B
over the selected time, then holds B. RANDOM at either selector draws that
endpoint on an attack. With TALK off, RANDOM A picks a static phone per attack.
Firmware m8-stimm-01 supplies physical input peaks before the gate and chain.
SENS adjusts the attack threshold for each instance.

SHIFT offsets the tract in semitones. TRIANGLE, SQUARE and S&H share SHIFT RATE
with BPM divisions at the start of its travel, followed by 0.05–10 Hz. DEPTH zero suspends the LFO. The wet tract runs
once on the mono sum. MIX preserves both original channels on the dry path.

GPL-3.0-only. Acoustic loci and resonator calibration adapted from STIMMVERK
(vst3/src/engine/Articulation.h and Votrax.h). TALK articulation follows
Felucca VOICE (firmware/src/eng_formant.c). Original VOICE calibration
copyright 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments.
