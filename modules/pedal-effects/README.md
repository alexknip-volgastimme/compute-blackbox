# COMPUTE LLFX — pedal effects

This source collection contains native 48 kHz effects, including circuit-inspired amplifiers, drives, dynamics and modulation, pitch and sequencing, glitch/granular processing, reverbs and formant synthesis. Install compatible packages through the [editor's LLFX library](https://alexknip-producer.github.io/compute-blackbox/editor.html#library). Check a module to install or update it, then add it to the desired chain. See the [complete current catalog](../../web/modules/catalog.json), [compiled packages](../../web/modules/pedal-effects-v1/) and [LLFX SDK](../../sdk/llfx/README.md). Additional adapted effects live in [EttoreBox](../ettorebox/). The current delays and reverbs require firmware supporting tails; newer modules require their respective host features.

| Effect | Controls |
|---|---|
| [RITMIK AMP (archived)](../../archive/llfx/ritmik-amp/) | Four channels with stock or Stomp tone stacks, gain, bass, mid, treble, presence, volume and input low cut. [Source and controls](ritmik-amp/README.md) |
| [PITSCHMASCHINE](pitschmaschine/) | Poly/classic pitch shifting, Static/Sequence/Alternate, editable 16-step micro presets, retrigger and momentary gliss. |
| STUTTER | Tempo/free-rate amplitude stutter with attack and tap retrigger. |
| STIMMASCHINE | External-input VS-6-inspired formant tract with TALK and shift modulation. |
| [GLITSCHMASCHINE](glitschmaschine/README.md) | Momentary, latched or automatic stereo stutter with independent Grain and Frame, preset tempo, destructive repeats and live bitcrushing. |
| CE Chorus | Rate, depth, mix |
| Dimension | Four original modes, mix |
| Phase 90 | Speed, depth |
| Small Stone | Rate, color (feedback), depth |
| [ROTOVIBE](../../docs/evidence/optical-vibe.md) | Speed A, Intensity, Mode, Volume, Bias, Stereo, Speed B, Ramp |
| Squash | Sustain, attack, level. One detector and gain stage process the mono sum. |
| Muff Pro | Sustain, filter, level, parallel mix. The 54.3 Green Russian Muff circuit retains both diode stages, the RAT output filter and 4× oversampling. |
| [FRAKTUR](fraktur.c) ([archived v2](../../archive/llfx/fraktur/FRAKTUR-v2.llfx)) | Stereo wavefolder based on [Airwindows Fracture2](../../archive/llfx/fraktur/FRAKTUR-LICENSE.txt) by Chris Johnson (MIT). Both channels share the same controls. DRIVE sets input gain from 0 to 10×. FRACTURE adds 0–8 stages. Beyond the first sine peak, THRESHOLD blends clipping into full wavefolding. VOLUME trims the wet signal before MIX blends in the dry signal on each channel. |
| [Triangle Muff v3 (archived)](../../archive/llfx/triangle-muff/triangle-muff-v3.llfx) | Sustain, tone, volume. Triangle Standard fuzz with two silicon feedback clippers and the loaded 100 kΩ bass/treble pot. |
| Reverse Delay | Time (250–1000 ms), feedback, dry and wet. One 24 kHz line reads each window backwards and feeds the stereo side tap. It uses 97,180 bytes of the shared 248 KiB state arena. |
| [OCTAVER v4](OCTAVER.md) | Monophonic GUITAR (down to E1) and BASS (down to A0) tracking, two sub octaves and one upper octave. All five levels use the 0–100 linear scale with unity at 50. |
| [POLYPITCH v6](poly-pitch-st.json) | Integer SHIFT −24…+24 st (default 0), MIX 100%, GLIDE 0 (3–603 ms). New ID 0x50505354. Install separately and recreate any [v5](../../archive/llfx/poly-pitch/) assignments. |
| [TRANSPOSE v1](TRANSPOSE.md) | Single-voice polyphonic transposition with fine tuning, pick recovery and a low-latency downshift after silence. |
| POLYOCTAVE | DRY, OCT −1 and OCT +1 independently mix the original and both shifted voices. |
| [Church Organ](../../web/modules/pedal-effects-v1/church-organ.llfx) | Pipe organ with independent 16′, 8′, 4′ and 2′ stops and DRY. The stops sound at −12, 0, +12 and +24 semitones. The wet path retains the 60 ms attack, 450 ms release and 0.4 Hz celeste. |
| [POLYHARM](polyharm/README.md) | Pitschmaschine HARMONY. Two interval voices and dry, fixed SOLA for chords, or YIN tracking in eight scales. |
| [NEBELMASCHINE](nebelmaschine/) | Eight independently panned grains, scale and pitch spread, frozen scan, motion, glide and straight, triplet or dotted tempo divisions. LCD name NEBEL. |
| [SCHWARZLOCH](schwarzloch/) | Stereo Plate, Hall and Blackhole with detuned input voices and modulated tank diffusers. Size, decay, damping, modulation depth and rate, pre-delay, dry and wet. |
| Room, Hall, Cathedral, Ambient | Each has its own eight-line feedback network tuning, modulation and decay. Controls are decay, tone, dry and wet. |
| Plate | Dattorro cross-coupled plate. Decay, tone, dry and wet. |
| [SPRING](SPRING.md) | Two dispersive springs with WET, DRY, DECAY, DWELL, TONE, WIDTH and footswitch KICK. |
| Shimmer | Octave-up feedback. Decay, tone, shimmer, dry and wet. |
| Gated | Gated tail. Hold, tone, dry and wet. |

All delays and reverbs expose Tails on the pedal and in the editor. On is the default. Bypass stops the send and lets the captured signal decay. Off discards the history. Reverse Delay renders its spillover on CPU0 and can run alongside a CPU1 reverb.

The synchronous modules process the current 8 or 16 stereo frames and retain per-instance history. The grain shifters read one mono history and spread the overlap search across samples. Wet grain delay varies with the read heads and alignment. POLYPITCH declares 765 frames for the fully wet default at unison. POLYOCTAVE and POLYHARM have an immediate dry path.

The fixed SOLA pitch shifters run one pass per voice over the available frames. The original 44.1 kHz grain durations and glide times are scaled to 48 kHz, which processes 8.84% more samples per second. The standard 512-offset SOLA search still uses a 64-sample correlation window and the same coarse and fine strides. Splitting candidates across frames bounds the search to 24 sample pairs per voice per frame. `make pitch-test` exercises the warmed modules and KENTAUR → RITMIK LEAD → CAB OPEN → POLYPITCH through all five DMA sizes. The PI32 model counts instructions. TIMER4 on the pedal measures deadlines and includes interrupt and memory timing in the live graph.


KENTAUR, RITMIK AMP, both Muffs, SQUASH, the three pitch modules, Church Organ and CAB OPEN feed their mono circuit with (L+R)/2. A fully wet mono circuit sends its result to both outputs. The three pitch modules mix the dry signal in mono and send the result to both outputs. The other modules with a separate dry or Mix control retain the input channels in the dry portion. CE Chorus, Dimension, Phase 90 and Small Stone retain the donor's stereo modulation. GLITSCHMASCHINE captures stereo material. Digital and Reverse Delay use one feedback line and the Pitschmaschine stereo return, with a 273-frame side tap at 48 kHz. The stereo side cancels when summed to mono.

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

### MISTRESS

[Measured E-Lady](ELADY.md) uses stereo dry, a shared mono feedback line and an optional second modulated tap.

PHASER displays FEEDBACK from −100% to +100%. The DSP holds the feedback
coefficient at the corresponding ±86% setting beyond either limit.

### HARMONIK FUZZ

Alex Knip’s [measured four-knob fuzz](harmonik-fuzz/) adds a latency-matched digital DRY MIX. Keep [PERCOLATOR v2](../../archive/llfx/percolator/) installed for older presets.

### Ampere Distortion

Ampere Distortion models a measured hardware unit of the v4 pedal. GAIN and BASS load the T1/D2 clipping stage together. TONE and VOLUME follow the loaded output network. The mono circuit uses 2× oversampling, COMPUTE voltage calibration and seven frames of reported latency at 48 kHz. This library release uses the profiled AMPERE DIGITAL v2 DSP under ID `0x414D4431`. [Source](ampere-distortion/) · [Earlier Ampere](../../archive/llfx/ampere/)

### Tommy OD

Tommy OD profiles a modified Timmy with an LM833N. Gain and Bass set the demand on the local clipping network. Feedback closes a second loop around Treble and the second stage. Version 3 retains the measured 2N7000 and 1N914 responses. The custom 3+1 germanium modification shifts the measured 1N34A forward curves to approach the original silicon level. Dry Mix adds the original stereo DI at the same seven-frame delay, independently of wet Volume. The range now runs to 200 (+6.02 dB), with unity at 100. The circuit runs at 96 kHz on CPU0. [Source](tommy-od/) · [Earlier Tommy Overdrive](../../archive/llfx/tommy/)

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
