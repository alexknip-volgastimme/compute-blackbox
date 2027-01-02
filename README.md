# <img src="docs/screenshots/compute-wordmark.svg" width="264" alt="COMPUTE" />

Free, open-source firmware for the **M-VAVE Black Box** guitar and bass pedal. Shift a chord through a 16-step sequence, freeze a note into a stereo cloud or run a model of a hand-built fuzz pedal into a clean amp.

[**0.792 ms from analog input to analog output**](#audio-engine--latency) with three effects active at 48 kHz in a hardware test.

[**Install COMPUTE**](https://alexknip-volgastimme.github.io/compute-blackbox/) · [**Try the demo**](https://alexknip-volgastimme.github.io/compute-blackbox/demo.html) · [**LLFX library**](https://alexknip-volgastimme.github.io/llfx.html) · [**Sound Editor**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [**Player’s guide**](docs/LLP.md#pedal) · [**Website**](https://alexknip-volgastimme.github.io/compute.html)

<p align="center">
  <img src="docs/screenshots/compute-hero.webp" width="560" alt="PITSCHMASCHINE on the COMPUTE pedal in sequence mode" />
</p>

## What’s new in 0.9.9-alpha

**CHAIN** now shows up to eight effects in two rows. Turn PARA to follow longer chains. The selected effect stays in view as the rows scroll.

**MINIMAL** uses the measured load of your rig to keep latency low. When the chain can run with a smaller buffer, the pedal waits for a pause in your playing before stepping down. On Legacy hardware, the engine can also change buffer sizes without restarting the audio clock, shortening the gap during a switch.

[Install the current release](#install-compute) · [Release notes](CHANGELOG.md) · [Explore Community Library α](#community-library-α)

## Experimental sound

- **[PITSCHMASCHINE](modules/pedal-effects/pitschmaschine/)** shifts a held chord through a 16-step sequence. Load **ARPEGGIATOR** under **Micro Preset**, set **RETRIG** to **ON** and pick a new chord to restart the pattern.
- **[NEBELMASCHINE](modules/pedal-effects/nebelmaschine/)** scatters fragments of a chord across the stereo field. Freeze the grains with the footswitch and keep the dry signal up to play a melody over the chord.
- **[STRECKWERK](modules/pedal-effects/streckwerk/)** catches the attack of a note and stretches the fragment into a pad. **NEXT TRIG** sustains the pad until the next attack.
- **[SPEKTRALMASCHINE](modules/pedal-effects/SPEKTRALMASCHINE.md)** rebuilds the input from up to 32 partials. Hold a spectrum and let the partials move across the stereo field.

<p align="center">
  <img src="docs/evidence/0.4.6/sequence.png" width="180" alt="PITSCHMASCHINE sequencer on the pedal" />
  <img src="docs/evidence/0.4.5/screens/nebelmaschine.png" width="180" alt="NEBELMASCHINE grain controls on the pedal" />
  <img src="docs/evidence/0.4.6/setup1.png" width="180" alt="STRECKWERK SETUP page" />
</p>

## Circuit Profiling

**Authentic, yet lightweight.** Put **CHORUS BBD** in front of **PLATFORM** and finish the chain with **CABINET**. The cabinet model uses compact filters, leaving the second core available for other effects.

[**AMPERE DISTORTION**](modules/pedal-effects/README.md#ampere-distortion) started as a one-off, hand-built pedal. The model reproduces the original circuit’s asymmetric clipping and response to picking dynamics. GAIN and BASS feed the same clipping stage, so the bass control changes how hard the low strings distort.

[**CHORUS BBD**](modules/pedal-effects/chorus-bbd.c) reproduces the uneven sweep of a hand-built bucket-brigade chorus. As the delay gets longer, the top end softens. The original pedal runs in mono. The model adds optional stereo expansion.

Hardware-based amp models cover clean, crunch and high-gain tones. [**PLATFORM**](modules/pedal-effects/platform.c) offers three tone stacks for clean sounds and the edge of breakup. [**CRUNCH 88 AMP**](modules/pedal-effects/crunch88.c) models the X88R crunch channel. [**RECTO AMP**](modules/pedal-effects/blackmesa.c) and [**PV52 AMP**](modules/pedal-effects/pv52.c) capture the high-gain character of the Mesa/Boogie Dual Rectifier and Peavey 5150 heads.

Circuit Profiling combines schematics with measurements of real pedals and amplifiers. The models run directly on the Black Box, with controls that respond in real time. [Circuit models](#more-circuit-models) · [Black Box voltage calibration](sdk/llfx/GAIN-STAGING.md#black-box-voltage-calibration)

## Audio engine & latency

The **48 kHz LL Modular Engine** processes compatible effects in the same audio block. Several drives and filters can run in series without adding a buffer of delay at every stage.

In a preliminary hardware test with three effects active and an eight-frame buffer, all four impulses measured **38 samples (0.792 ms)** from analog input to analog output after subtracting the RME reference offset. Latency varies with the buffer and the chain. For example, a pitch shifter needs a window of recent audio to shift a note.

Choose **MINIMAL** for the quickest response or **AUTO SAFE** for more processing headroom. **BASE LATENCY** describes the engine’s contribution. Additional effect latency may apply.

[Measurement setup](https://alexknip-volgastimme.github.io/note-latency.html) · [Engine architecture](#ll-modular-engine)

## Build a signal chain

Start with the optional [Basic Pack](https://alexknip-volgastimme.github.io/compute.html#basic-pack) or install individual effects from the [Library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library). Each LLFX effect installs and updates independently of the firmware.

For bass, put **MUFF PRO** on one branch and leave the other clean. Blend both at **MERGE** to keep the attack and low end alongside the fuzz. A chain holds up to 16 effects in series or 14 with **SPLIT** and **MERGE**, depending on processing power and memory. [Parallel routing](docs/LLP.md#splitmerge)

## Community Library α

[Open Community Library α](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html?source=community#library) to try effects shared by independent developers. Sound Editor opens **Official** by default. Switch to **Community α** under **Library** to search by name, category or developer.

1. Open **Details** to see who made an effect, view its source and check its memory requirements.
2. Connect your pedal over USB or use Bluetooth with library writes enabled.
3. Choose **Install**, then **Add** to put the effect in your chain.

You can browse and install without an account. Community effects may be experimental.

To share your own effect, [build the SDK example](https://github.com/alexknip-volgastimme/COMPUTE-community/blob/main/CONTRIBUTING.md#getting-started), test it in [COMPUMULATOR](docs/COMPUMULATOR.md) and [submit the source for review](https://github.com/alexknip-volgastimme/COMPUTE-community/blob/main/CONTRIBUTING.md). You can also [suggest an effect](https://github.com/alexknip-volgastimme/COMPUTE-community/issues/new?template=suggest-an-effect.yml).

## Sound Editor

Drag effects between paths, edit individual pitch steps and switch scenes in the browser. The [Demo Editor](https://alexknip-volgastimme.github.io/compute-blackbox/demo.html) runs on a virtual pedal and saves edits locally. The demo is silent.

<p align="center">
  <a href="docs/evidence/0.4.6/pitschmaschine-desktop.png"><img src="docs/evidence/0.4.6/pitschmaschine-desktop.png" width="720" alt="PITSCHMASCHINE controls and pitch sequencer in Sound Editor" /></a>
</p>

[Sound Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) connects over USB or Bluetooth. **Library** installs effects, models and cabinet impulses. **Memory** shows available space and exports a bank with effects as a [.compute-pack](docs/SOUND-PACK.md). [Copilot](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#copilot) puts performance controls on one screen.

### Connecting the editor

Choose **USB → Connect** in Sound Editor. For wireless editing, set the pedal to **Bluetooth → Device**, choose **Bluetooth → Connect** in the editor, select COMPUTE and confirm pairing on the pedal.

Chrome on Android supports Web Bluetooth. First pairing can time out. On iPhone or iPad, [Bluefy](https://apps.apple.com/app/id1492822055) and the [beacio](https://beacio.com/) Safari extension are experimental options. [Bluetooth setup and diagnostics](docs/BLE-FIRST-CONNECTION.md)

An independent open-source Android app, [COMPUTE Mobile](https://github.com/cciffi369/compute-mobile) (GPL-3.0, [APK releases](https://github.com/cciffi369/compute-mobile/releases/latest)), wraps the web editor protocol in Capacitor with a mobile-first UI for Scenes, Tone editing, presets, and advanced settings over BLE. Connect inside the app rather than through Android Bluetooth Settings.

## Play it on the pedal

Keep the amp and cabinet on for a whole song. Start clean in **A**, add chorus in **B**, switch to drive in **C** and bring in delay for the solo in **D**. The four scenes in a preset share routing and knob settings. Each scene switches effects on or off independently.

- **CHAIN** opens the rig for editing. Tap PARA on a block to toggle the effect. Hold PARA for routing and editing options.
- **LIVE** puts scenes or presets on the footswitches. Tap HOME to switch between CHAIN and LIVE. Hold the right footswitch for an assigned effect gesture, such as a pitch glide or freeze. Hold both switches for the tuner.
- **Presets** store complete rigs, with 40 slots per bank and up to eight banks as space permits. Micro presets recall settings for a single effect.
- **MIDI** connects an expression pedal to multiple parameters, changes scenes and syncs effects to MIDI Clock. **USB Audio** records the dry input or processed stereo signal and routes recorded takes back through the pedal.

[Pedal controls](docs/LLP.md#pedal) · [Tempo and tap](docs/LLP.md#master-bpm-and-midi-clock) · [MIDI guide](docs/MIDI-CONTROL.md) · [USB routing](docs/LLP.md#usb-audio)

### Chocolate Editor

With **LIVE FSW → Presets** on the Black Box and the **Scenes** template on M-VAVE Chocolate, the pedal steps through presets and the controller selects scenes A–D. The **Performance** template puts scene changes on A and B and effect gestures on C and D.

The [Chocolate Editor](https://alexknip-volgastimme.github.io/compute-blackbox/chocolate.html) supports Chocolate Plus in mode **U** and selected original Chocolate controllers (experimental). [Connection and templates](docs/CHOCOLATE.md)

## Install COMPUTE

The [installer](https://alexknip-volgastimme.github.io/compute-blackbox/) detects both Legacy and Modern Black Box revisions. **Current** installs **0.9.9-alpha**. Choose **Previous** for [0.9.7](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.9.7).

Connect the pedal over USB and open the installer in desktop Chrome or Edge. Choose **Connect**, allow MIDI and SysEx access, then select **Install COMPUTE**.

Keep USB and power connected until verification finishes.

## LLFX · the effects library

The [active catalog](web/modules/catalog.json) includes original COMPUTE designs, measured circuit models and adaptations of other open-source projects. Each native module provides the audio processing and controls for both the pedal and Sound Editor.

**[PLATFORM](modules/pedal-effects/platform.c)** — An ideal clean amp for both external pedals and COMPUTE’s built-in effects. Choose from three tone stacks and dial in just enough gain to reach the edge of breakup. Switch on Jazz to keep the EQ and bypass the nonlinear stages.

### Amp modeling

Hardware-based models of the [Marshall JVM](modules/pedal-effects/jvm-od1.c), [Mesa/Boogie Dual Rectifier](modules/pedal-effects/blackmesa.c), [Peavey 5150](modules/pedal-effects/pv52.c) and [Bogner Ecstasy](modules/pedal-effects/xtc.c) capture the character of their preamp channels and power stages.

### More circuit models

**[MUFF PRO v6](modules/pedal-effects/MUFF-PRO.md)** — Based on a modified Sovtek Big Muff, with two interacting clipping stages, a measured RAT-style filter, optional Sovtek tone stack and a separate dry blend.

**[HARMONIK FUZZ v2](modules/pedal-effects/harmonik-fuzz/README.md)** — A measured model of a hand-built, four-knob Harmonic Percolator-derived fuzz. Coupled nonlinear stages capture its asymmetric drive and overload recovery.

**[MISTRESS](modules/pedal-effects/ELADY.md)** — Based on measurements of an analog flanger pedal, with swept delay and feedback, fixed Filter mode, a manual delay offset and optional stereo processing.

**[TOMMY OD](modules/pedal-effects/tommy-od/)** — A distant cousin of the Tube Screamer with three asymmetrical clipping modes — 2N7000 MOSFET, 3+1 germanium (1N34A) and 1+2 silicon (1N914) — plus a stereo dry blend.

**RED LLAMA** — A native circuit model of the CMOS-based Red Llama overdrive, fitted and tested against published measurements of a physical Musikding DIY clone. Version 2 uses 2× oversampling for both nonlinear stages.

The LLFX SDK provides a measured Black Box voltage reference of **1.62 V peak at digital full scale** for circuit models, so the analog input level and modeled circuit thresholds use a common scale. [Black Box voltage calibration](sdk/llfx/GAIN-STAGING.md#black-box-voltage-calibration)

[Ampere Distortion source](modules/pedal-effects/ampere-distortion/) · [Tommy OD source](modules/pedal-effects/tommy-od/) · [RED LLAMA source](modules/pedal-effects/red-llama.c)

### Selected effects

| Module | Instrument or effect |
| --- | --- |
| [HARD GATE](modules/pedal-effects/HARD-GATE.md) | Fast stereo gate for high-gain rigs. Place it after the amp and key it from the original guitar input. |
| [MULTIGATE](modules/pedal-effects/MULTIGATE.md) | Three-band mono noise gate keyed from RAW INPUT. Start with it before drive and amp. |
| [PITSCHMASCHINE](modules/pedal-effects/pitschmaschine/) | Polyphonic or classic monophonic pitch shifting, an editable pitch sequencer and foot-controlled gliss. |
| [STEREO VCF](modules/pedal-effects/stereo-vcf.c) | Place it after a drive and turn up ENV. Your clean picking dynamics still open the filter. Sync the LFO to tempo and raise WIDTH to offset the sweeps in the two channels. |
| [OCTAVER](modules/pedal-effects/OCTAVER.md) | New monophonic period tracker and synthesized octave voices (−2, −1, +1), with a BASS range down to A0 (27.5 Hz). |
| [SYNFORMER24](modules/pedal-effects/POLY24.md) | Experimental 24-band waveshaping and approximate resynthesis with oscillatory release, drift and resonant filtering. |
| [SPEKTRALMASCHINE](modules/pedal-effects/SPEKTRALMASCHINE.md) | Experimental additive spectrum resynthesis with up to 32 partials, spectral glide, moving stereo positions and hold. |
| [NEBELMASCHINE](modules/pedal-effects/nebelmaschine/) | Up to 48 overlapping grains, stereo processing, freeze and regenerative feedback. |
| [STRECKWERK](modules/pedal-effects/streckwerk/) | Attack-triggered loops and granular time stretching. |
| [GLITSCHMASCHINE](modules/pedal-effects/glitschmaschine/) / [STUTTER](modules/pedal-effects/stutter/) | Glitch, freeze and stutter for live rhythmic audio processing. |
| [REPEAT](modules/pedal-effects/repeat.md) | Foot-controlled stereo repetition, grid variation, pitch, decay and automatic or momentary triggering. |
| [QUADRAMASCHINE](modules/pedal-effects/quadramaschine/) | Four-voice polyphonic harmonizer and wavefolder. Shift whole chords or harmonize single-note lines in key. Each voice has its own interval, level and pan. |
| [PALINDROM DLY](modules/pedal-effects/PALINDROM-DLY.md) | Stereo reverse delay with RAW INPUT phrase retriggering and repeats that alternate direction. |
| [SCHWARZLOCH](modules/pedal-effects/schwarzloch/) | Modulated stereo Plate, Hall and Blackhole reverb on CPU0. Use MINIMAL with NAM and CAB IR Short. |
| [STIMMASCHINE](modules/pedal-effects/stimmaschine/) | External-input formant processing and attack-triggered TALK articulation. |
| [CHORUS ENSEMBLE](modules/pedal-effects/CHORUS-ENSEMBLE.md) / [ROTORMASCHINE](modules/pedal-effects/rotormaschine.c) | One- to six-voice chorus with DECOUPLE, and dual-rotor modulation with inertia and Doppler. |
| [CABINET](modules/pedal-effects/cabinet/README.md) | Eleven guitar and bass cabinets, 58 cabinet and mic combinations and optional stereo early room reflections, with no long IR convolution. |
| [ROTOVIBE](modules/pedal-effects/optical-vibe.json) / [MISTRESS](modules/pedal-effects/ELADY.md) | Optical Uni-Vibe-inspired modulation and a measured analog flanger. |
| [TRANSPOSE](modules/pedal-effects/transpose.json) | Polyphonic pitch transposition up or down an octave with attack control. |
| [MIC PRE](modules/pedal-effects/mic-pre.json) | Clean digital gain to +48 dB, SM58-oriented vocal EQ and compression. |
| [AMPERE DISTORTION](modules/pedal-effects/ampere-distortion/) / [MUFF PRO](modules/pedal-effects/MUFF-PRO.md) / [HARMONIK FUZZ](modules/pedal-effects/harmonik-fuzz/README.md) | Circuit models based on measurements of custom-built pedals. |
| [KENTAUR](modules/kentaur/) | Circuit-inspired drive. |
| [3 BAND EQ](modules/pedal-effects/eq/three-band-eq.json) | Stereo low and high shelves, tunable mid bell and output gain. MID FREQ and MID Q are on the second panel page. |
| [CAB IR](modules/pedal-effects/cab-ir/) / [NAM](modules/nam/) | Impulse convolution and experimental low-latency dual-core NAM (A2-Lite) with TONE3000 integration. |

FET COMP and OPTO COMP have independent dry levels for parallel compression. Select **New** in the Library to browse effects by the date they first appeared, newest first.

[LLFX highlights and catalog](https://alexknip-volgastimme.github.io/llfx.html) · [Browse and install LLFX](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [Module sources](modules/) · [LLFX SDK](sdk/llfx/README.md)

## LL Modular Engine

| Layer | Role |
| --- | --- |
| Audio core | Native 48 kHz processing, direct routing, Smart Gate, tuner, Master volume and clipping diagnostics. |
| Synchronous DSP | CPU0 processes compatible LLFX on the current audio block, rather than queueing another block per effect. |
| CPU1 | Shared worker resources for wet effects, convolution tails, split processing and optional module-specific analysis or synthesis (SPL2). |
| DMA policy | MINIMAL prioritizes latency. AUTO SAFE leaves more headroom. FIXED offers 8, 16, 32, 64 or 128 frames. Modules may declare a static or mode-dependent minimum size. |
| LLFX runtime | Native executable modules, independent instances, metadata-driven controls, compatibility and resource/deadline admission. |
| Storage | Banks, effects, impulses and models share space. Export a bank as .llb or one preset as .llp. |
| Performance | LLP, scenes, tempo, MIDI, micro presets and module footswitch services. |

DMA period, algorithmic latency and measured ADC-to-DAC latency are distinct. CPU1 resources are shared: NAM, long IR, wet workers and SPL2 may compete depending on the active graph. Not every combination is admissible. Per-preset overclock settings remain experimental.

[Architecture](docs/COMPUTE-SPEC.md) · [DMA recovery](docs/DMA-ADAPTIVE-RECOVERY.md) · [Minimum DMA](sdk/llfx/MINIMUM-DMA.md) · [SPL2](docs/LLFX-SPL2.md) · [Preset banks](docs/PRESET-BANK.md) · [Bench measurements](docs/BENCH.md)

### Master EQ

Hold HOME and choose **Master EQ** to adjust the sound of every preset for a particular room or amplifier.

Turn PARA to select **OFF** or slot **1–3**. Press PARA to leave the slot selector, then turn and press it to edit a band. Changes are audible immediately. Choose **Save** or back out with HOME to store the three slots and the selected position using the regular Global save.

Master EQ applies to the physical stereo output after the chain and before Master volume. Its shelves are 120 Hz and 4 kHz. The mid bell ranges from 80 Hz to 6 kHz, with Q from 0.4 to 10. All three bands offer ±12 dB in 1 dB steps. Leave enough output headroom when boosting. The **3 BAND EQ** LLFX uses the same filters inside a chain and adds ±12 dB output gain.

### Models and impulses

Experimental dual-core Neural Amp Modeler (NAM) provides low-latency playback of compatible A2-Lite captures, with local import and TONE3000 integration. Shared hardware resources limit simultaneous use with certain spatial and spectral effects.

Import compatible local `.nam` / `.namb` captures in the editor or use **Browse TONE3000** from a NAM or CAB IR block. NAM requires the supported 48 kHz A2-Lite architecture; arbitrary NAM models are not supported. CAB IR uses installed impulses, with a 512-tap Short mode and a Long mode of up to 8192 taps.

Each imported NAM bank contains its own engine. Replacing a NAM engine can make its Micro Presets incompatible. [NAM DUAL compatibility](modules/nam/README.md#replacing-nam)

TONE3000 downloads require its authorization flow. Imported resources and saved presets can be recalled offline. Powered by [TONE3000](https://www.tone3000.com). [API and integration terms](https://www.tone3000.com/api).

## Hardware compatibility and limitations

0.9.9-alpha is in active development. Complex rigs can still produce a brief gap when switching presets or scenes. Hardware testing continues for sustained USB audio, Bluetooth reconnection and demanding combinations of NAM, convolution and spectral effects. Include the firmware version and diagnostic output in issue reports. [Roadmap](docs/ROADMAP.md) · [Bench records](docs/BENCH.md)

## Contributing

Tell us how COMPUTE sounds in your rig, report a bug or share an effect you’ve built. You can contribute without writing code or owning a pedal.

[**Contributing guide**](docs/CONTRIBUTING.md) · [Issues](https://github.com/alexknip-volgastimme/compute-blackbox/issues) · [Pull Requests](https://github.com/alexknip-volgastimme/compute-blackbox/pulls) · [LLFX SDK](sdk/llfx/README.md)

## Develop for COMPUTE

The repository includes firmware, browser tools, the native LLFX SDK, module sources, host tests and **COMPUMULATOR**, a two-core pi32v2 emulator for packaged firmware, LLFX, DI audio and deadline diagnostics. Distinguish software-model results from physical measurements.

On x86-64 Linux, install Git, Make, a C compiler, Python 3, curl, xz and CA certificates. The setup script verifies the pinned JieLi toolchain archive.

```sh
sh tools/setup-toolchain.sh
make check
```

- `make m8` — build the historical M8 target; use the current paired release/profile instructions for Legacy and Modern.
- `make test` — host checks.
- `make installer-check` — installer/catalog and simulated updates (Node 22+).
- `make pedal-effects-test` — build/test the effects collection.
- `make compumulator-test` / `make compumulator-example` — emulator tests and an end-to-end example (Rust required).

An existing toolchain can be selected with `JIELI_TOOLCHAIN=/absolute/path/to/toolchain`. Serve the browser tools locally with:

```sh
python3 -m http.server 8080 --directory web
```

Open `http://localhost:8080`. For the CLI installer, use `npm ci --prefix tools` followed by `node tools/flash.mjs --dry-run` before an intentional flash. Always use matching package/manifest pairs.

| Documentation | Purpose |
| --- | --- |
| [Engineering index](docs/ENGINEERING.md) | Build profiles, release procedure, focused checks |
| [Player's guide](docs/LLP.md) | Pedal controls, editor, scenes and LLP |
| [LLFX SDK](sdk/llfx/README.md) / [UI 2 controls](sdk/llfx/CONTROLS.md) | Module format, controls and examples |
| [SPL1](sdk/llfx/SPL1.md) / [SPL2](docs/LLFX-SPL2.md) / [Minimum DMA](sdk/llfx/MINIMUM-DMA.md) | Split processing and module requirements |
| [COMPUMULATOR](docs/COMPUMULATOR.md) / [DSP profiling](docs/DSP-PROFILE.md) | Emulation, timing and resource measurements |
| [Roadmap](docs/ROADMAP.md) / [Development history](docs/DEVELOPMENT-STATE.md) / [Bench](docs/BENCH.md) | Development history and open validation |

## License and credits

COMPUTE is distributed under [GNU GPL v3](LICENSE). It builds on documented work from Pitschmaschine, EttoreBox, OpenPocket and other upstream projects; third-party components retain their applicable licenses and attributions. See [NOTICE](NOTICE.md) and [LICENSES](LICENSES/) for the full provenance, including vendor inputs.

An independent project by Alex Knip (VOLGASTIMME), unaffiliated with M-VAVE.

## Support VOLGASTIMME

**Support VOLGASTIMME** · <a href="https://t.me/tribute/app?startapp=dVJH">Tribute <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/telegram.svg" width="16" height="16" alt=""></a> · <a href="https://boosty.to/volgastimme/donate">Boosty <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/web.svg" width="16" height="16" alt=""></a>
