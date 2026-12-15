# <img src="docs/screenshots/compute-wordmark.svg" width="264" alt="COMPUTE" />

**Not an emulation.**

**A low-latency, modular multi-effects platform for the M-VAVE Black Box, with a focus on experimental pitch processing, glitch and synth effects.**

*48 kHz · LL Modular Engine · LLFX*

**Measured analog input-to-output latency as low as 0.79 ms with three active effects.**

<sub>Preliminary hardware measurement: 38 samples (0.792 ms) at 48 kHz / DMA8, after subtracting the RME reference offset. All four test impulses returned the same delay. Latency depends on the active effects and DMA configuration; full hardware qualification is ongoing.</sub>

[**Install COMPUTE**](https://alexknip-volgastimme.github.io/compute-blackbox/) · [**Sound editor**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [**LLFX library**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [**Copilot**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#copilot)

<p align="center">
  <img src="docs/screenshots/compute-hero.webp" width="560" alt="PITSCHMASCHINE on the COMPUTE pedal, in sequence mode" />
</p>

<p align="center"><sub>PITSCHMASCHINE — photo-based illustration of the on-device interface.</sub></p>

COMPUTE is independent, open-source firmware for guitarists, bassists and sound designers who want to build their own instrument rather than choose from a fixed collection of effects. It replaces the supported Black Box's factory firmware with a modular audio engine, a live performance interface and a library of independently installable DSP modules.

The idea is simple: keep the fundamental audio path as short as practical, load only the effects you need, and make the same hardware useful for everything from a conventional amp-and-cab rig to pitch sequencing, granular textures, stutter and formant synthesis.

[COMPUTE 0.4.6](docs/evidence/0.4.6/) adds inline effect groups, pedal behavior settings in SETUP and a compact sequencer. Hold and turn PARA to change length directly on the graph. HOME returns to the effect. Update firmware before updating the 14 changed COMPUTE modules. To keep installed effects, uncheck **Install basic modules** and use **Update all** in the library after reconnecting.

> **Development preview · pre-alpha.** The installer offers the latest [COMPUTE release](web/catalog.js) for Legacy and Modern. The editor reads the installed firmware version from the connected pedal. Read the [hardware compatibility and limitations](#hardware-compatibility-and-limitations) before flashing.

> **Important — not yet release-ready:** Reliable NAM playback, USB MIDI, BLE MIDI and USB Audio are still under development and have not completed end-to-end testing and stabilization on physical hardware. Some of these features are already implemented and usable in development builds, but their presence does not imply stable support. Do not rely on them for critical live or recording work yet.

> **Editor status:** The browser editor and Copilot are still works in progress. Their workflows, interface and reliability are not finalized; expect incomplete features, UI changes and occasional issues in development builds.

## Designed for playing

- **Build your own pedal.** Install individual LLFX effects, combine them in a serial chain of up to 16 slot addresses or a two-slot parallel route, and edit them on the hardware. Available DSP and memory determine actual chain capacity.
- **Play without a computer.** Save 40 named, color-coded presets with four performance scenes (A/B/C/D). Scenes share routing and parameter settings but independently enable or bypass effects. Recall them with the footswitches, MIDI or Copilot.
- **Make effects part of the performance.** Use preset BPM, tap tempo, attack-based Auto Tap, external USB MIDI Clock, rhythmic divisions, attack/retrigger behavior and momentary footswitch gestures supported by individual modules.
- **Find a sound and reuse it.** LLFX micro presets recall module settings inside any compatible instance; LLP presets save the complete rig independently.
- **Use it as a connected instrument.** The developing browser editor handles chains, presets, modules, IR and compatible NAM resources. Copilot is a dedicated live control view; both are unfinished. USB Audio, reamping and MIDI connectivity remain experimental; Smart Gate, Master volume, a silent tuner and diagnostics are part of the platform.

[Player's guide: controls, presets, scenes and MIDI](docs/LLP.md)

## On the pedal

<p align="center">
  <a href="docs/pedal-ui.png"><img src="docs/pedal-ui.png" width="800" alt="Eight firmware-rendered LCD screens: Main, Live, presets, confirmation, Chain, Move FX, effect parameters and Parallel" /></a>
</p>

<p align="center"><sub>Actual LCD renderer output from an earlier M8 build. Current labels and controls may differ.</sub></p>

[Pedal controls and performance guide](docs/LLP.md)

## Sound Editor

Edit the signal chain, preset and scene assignments, and LLFX parameters from the browser. The editor and Copilot are still under development.

<p align="center">
  <a href="docs/screenshots/pitschmaschine-editor.png"><img src="docs/screenshots/pitschmaschine-editor.png" width="520" alt="Actual COMPUTE Sound Editor showing PITSCHMASCHINE, the effect chain and pitch sequence parameters" /></a>
</p>

<p align="center"><sub>PITSCHMASCHINE · 16-step pitch sequencer in the development editor. Click to enlarge.</sub></p>

[Open Sound Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [LLFX library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [Copilot](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#copilot)

## LLFX · the effects library

LLFX is a native executable effects format, not a collection of fixed presets or a model-capture format. Each module brings its own DSP implementation, controls and parameter descriptors. The firmware loads compatible code into executable memory and allocates state for each instance. Modules can be installed, updated or removed independently of the firmware.

The [current catalog](web/modules/catalog.json) contains original COMPUTE designs, circuit-inspired algorithms and adaptations from EttoreBox and OpenPocket. The optional [basic kit](web/basic/manifest.json) contains 30 modules selected by [stable LLFX IDs](tools/basic-pack.json). These counts describe the current catalog, not the number of effects that fit on a single pedal at once.

### Selected instruments and effects

| Module | What it does |
| --- | --- |
| [RITMIK AMP](modules/pedal-effects/ritmik-amp/) | Four algorithmic amp channels: Twin-inspired clean, Bassman-inspired breakup, Orange-inspired crunch and SLO-inspired lead. Switchable Stomp tone stack; separate cabinet processing. |
| [KENTAUR](modules/kentaur/) | Circuit-modelled germanium overdrive with parallel signal blending. |
| [AMPERE DISTORTION](modules/pedal-effects/ampere/) / [PERCOLATOR](modules/pedal-effects/percolator/) / [TOMMY](modules/pedal-effects/tommy/) | Original and circuit-inspired drives with independent dry blending. |
| [PITSCHMASCHINE](modules/pedal-effects/pitschmaschine/) | Polyphonic or classic monophonic pitch shifting, editable 16-step pitch sequencing, retrigger and foot-controlled gliss. |
| [GLITSCHMASCHINE](modules/pedal-effects/glitschmaschine/) | Stereo glitch, freeze and stutter, tempo sync, grain/frame control and live degradation. |
| [NEBELMASCHINE](modules/pedal-effects/nebelmaschine/) | 48-voice granular processing with variable grain size, Freeze and regenerative feedback. |
| [SCHWARZLOCH](modules/pedal-effects/schwarzloch/) | Modulated stereo Plate, Hall and Blackhole reverb on the CPU1 wet worker. |
| [STIMMASCHINE](modules/pedal-effects/stimmaschine/) | External-input VS-6-inspired formant modulation with attack-triggered TALK articulation and a tempo/free-running shift LFO. |
| [CAB IR](modules/pedal-effects/cab-ir/) / [CAB OPEN](modules/pedal-effects/cab-open/) | 48 kHz impulse convolution with an optional CPU1 long tail, or algorithmic speaker models. |
| [NAM](modules/nam/) | Experimental dual-core A2-Lite capture playback at 48 kHz. Hardware activation and CPU1 stability remain under investigation. |

The library also includes compressors, graphic and parametric EQ, chorus, flanging, phasing, tremolo, delay, reverbs, harmonizers, octave effects, organ/synth effects and adapted amplifier models.

[Browse and install LLFX](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [Compiled modules](web/modules/pedal-effects-v1/) · [Module sources](modules/) · [LLFX SDK](sdk/llfx/README.md)

## LL Modular Engine

The engine is the foundation of COMPUTE. Its real-time design separates the audio core, DSP scheduling, module storage and performance controls.

| Layer | Role |
| --- | --- |
| Audio core | Native 48 kHz processing, direct digital routing, gate, tuner, Master volume and clipping diagnostics. |
| Synchronous DSP | CPU0 processes compatible LLFX on the current audio block rather than adding a queued block for every effect. |
| Worker profiles | CPU1 can render appropriate delay/reverb wet paths and convolution tails; experimental NAM layer splitting also uses both cores. |
| Latency policy | MINIMAL adapts to the graph; FIXED offers DMA 8, 16, 32, 64 or 128 frames. Per-preset overclock settings are experimental. |
| LLFX runtime | Native modules, independent instance state, metadata-driven controls, compatibility and resource/deadline admission. |
| Performance layer | LLP presets, scenes, MIDI, tempo and module footswitch services. |

An empty, settled direct route avoids optional effect buffering. DMA periods, algorithmic latency and measured ADC-to-DAC latency are different things: a low buffer setting is not a promise of zero analog latency. Pitch processing, wet workers and USB streams have their own timing and memory requirements.

The architecture is intended to let new effects evolve without rebuilding the firmware. [Architecture specification](docs/COMPUTE-SPEC.md) · [DSP profiling](docs/DSP-PROFILE.md) · [LLFX execution profiles](sdk/llfx/README.md)

## Get started

1. COMPUTE supports two 1 MiB AC791N Black Box layouts. The installer checks the physical JLFS layout and preserves the native bootloader. Legacy starts at `0x4000`. Modern starts at `0x6000` and is experimental pending hardware acceptance. V23 was tested in COMPUMULATOR. V22 requires the same compatible layout and OTA protocol.
2. Open the [firmware installer](https://alexknip-volgastimme.github.io/compute-blackbox/) in desktop Chrome or Edge. Connect one pedal over USB, grant MIDI/SysEx access and click **Install firmware**. Choose a private backup folder if prompted. Factory migration clears user sounds and settings after confirmation. Do not disconnect USB during the update.
3. On compatible current firmware, use **Back up modules & user space** before updates or destructive operations. **Install basic modules** replaces the installed module collection; leave it unchecked to preserve that collection. Restore and Clear require confirmation.
4. Open the [editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html). Connect, install compatible modules from the LLFX library, add them to a chain and save an LLP preset. Edit or recall sounds on the pedal itself.
5. For performance, open [Copilot](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#copilot) in a Web MIDI-capable browser, including Android Chrome with USB OTG. Switch scenes, navigate presets and use the pedal's tuner.

Firmware and LLFX packages are distributed through the repository-backed installer and catalog. Older builds are retained for controlled comparison. Use the exact build ID when reporting a fault.

### Models and impulses

Import compatible local `.nam` / `.namb` captures in the editor or use **Browse TONE3000** from a NAM or CAB IR block. NAM requires the supported 48 kHz A2-Lite architecture; arbitrary NAM models are not supported. CAB IR uses installed impulse resources: Short uses 512 taps, Long can extend the tail to 8192 taps. See the [NAM guide](modules/nam/) and [CAB IR guide](modules/pedal-effects/cab-ir/).

TONE3000 downloads require its account/authorization flow. Imported resources and saved presets can be recalled offline. Powered by [TONE3000](https://www.tone3000.com). [API and integration terms](https://www.tone3000.com/api).

## Hardware compatibility and limitations

[Restore Stock · Experimental](docs/RESTORE-STOCK.md) selects V20 for Legacy and V23 for Modern. It checks factory files locally, saves a private backup and verifies all 120 sounds after restart. Automatic or manual MIDI selection works with arbitrary port names. A physical Legacy pedal completed COMPUTE 0.4.0 → stock V20 (all 120 factory sounds matched M-EFCS) → OpenPocket → COMPUTE 0.4.0 on 2026-12-15. An unknown installed-version display did not prevent the tested OpenPocket migration. To leave COMPUTE for OpenPocket, restore stock V20 first, then use OpenPocket's installer; direct third-party installation over COMPUTE is not supported. Modern V23 → COMPUTE → V23 is model-tested and awaits hardware acceptance. The COMPUTE installer does not convert the native SPL between Legacy and Modern (V20 ↔ V23). [Physical evidence and compatibility routes](docs/RESTORE-STOCK.md#аппаратные-переходы--2026-12-15).

- **NAM CPU1:** some captures report **NAM needs CPU1** even in an empty preset. The current diagnostic build investigates this issue; emulator success is not proof of physical compatibility.
- One active NAM reserves CPU1. Long CAB, wet workers/tails and USB streaming can compete with it. Other effects are limited by executable SRAM, state RAM and callback deadlines. The engine can reject a graph rather than admit an unsafe workload.
- **USB MIDI and BLE MIDI:** end-to-end control, timing, reconnection and coexistence under DSP load are not fully tested or stabilized. USB MIDI is used by the browser tools, but this does not establish full MIDI reliability.
- **USB Audio:** capture, playback, full-duplex streaming and reamping at supported host rates remain experimental and require sustained hardware validation, including recovery and coexistence with MIDI.
- Absolute calibrated analog latency, sustained worst-case workloads, clock drift and overclock behavior remain to be qualified. See the [roadmap](docs/ROADMAP.md) and [bench records](docs/BENCH.md).
- Back up before experiments. Pre-M6 rollback changes the storage layout and erases installed effects. Interrupted updates may need the matching package's Resume procedure; a device in mask-ROM UBOOT needs its board-specific recovery procedure. See [offline device backup and USB ROM recovery](docs/RECOVERY.md) for the experimental tools and hardware test sequence.

## Develop for COMPUTE

COMPUTE includes firmware, the native LLFX SDK, module sources, browser tools, host tests and **COMPUMULATOR**, a two-core pi32v2 emulator for exercising packaged firmware and modules, DI audio and deadline diagnostics.

On x86-64 Linux, install Git, Make, a C compiler, Python 3, curl, xz and CA certificates. The setup script verifies the pinned JieLi toolchain archive.

```sh
sh tools/setup-toolchain.sh
make check
```

- `make m8` — build the current M8 firmware target; the matching package and manifest are written under `build/`.
- `make test` — host-only checks.
- `make installer-check` — installer/catalog and simulated update checks (Node 22+).
- `make pedal-effects-test` — build and test the effects collection.
- `make compumulator-test` / `make compumulator-example` — emulator tests and an end-to-end example (Rust required).

An existing toolchain can be selected with `JIELI_TOOLCHAIN=/absolute/path/to/toolchain`. To run the browser tools locally:

```sh
python3 -m http.server 8080 --directory web
```

Open `http://localhost:8080`. For the CLI installer, use `npm ci --prefix tools` followed by `node tools/flash.mjs --dry-run` before an intentional flash. Always use matching package/manifest pairs.

| Documentation | Purpose |
| --- | --- |
| [Roadmap & current state](docs/ROADMAP.md) | Implemented features, active work and remaining release gates |
| [Player's guide](docs/LLP.md) | Pedal controls, editor, MIDI and LLP format |
| [LLFX SDK](sdk/llfx/README.md) | Module format, ABI, build tools and micro presets |
| [Extended controls](sdk/llfx/CONTROLS.md) / [Split processing](sdk/llfx/SPL1.md) / [Optional CPU1 messages](docs/LLFX-SPL2.md) | SDK extensions |
| [COMPUMULATOR](docs/COMPUMULATOR.md) | Firmware and module emulation |
| [DSP profiling](docs/DSP-PROFILE.md) | Build-specific emulator results |
| [Architecture specification](docs/COMPUTE-SPEC.md) | Design and original milestone requirements |
| [Development state](docs/DEVELOPMENT-STATE.md) / [Bench](docs/BENCH.md) / [Handoff](docs/HANDOFF.md) | Engineering history, physical evidence and diagnostic context |

## License and credits

COMPUTE is distributed under [GNU GPL v3](LICENSE). It builds on documented work from Pitschmaschine, EttoreBox, OpenPocket and other upstream projects; third-party components retain their applicable licenses and attributions. See [NOTICE](NOTICE.md) and [LICENSES](LICENSES/) for the full provenance, including vendor inputs.

Independent community firmware. Not an official M-VAVE product.

## Support VOLGASTIMME

**Support VOLGASTIMME** · <a href="https://t.me/tribute/app?startapp=dVJH">Tribute <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/telegram.svg" width="16" height="16" alt=""></a> · <a href="https://boosty.to/volgastimme/donate">Boosty <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/web.svg" width="16" height="16" alt=""></a>
