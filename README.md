# <img src="docs/screenshots/compute-wordmark.svg" width="264" alt="COMPUTE" />

**Built for the lowest possible latency on the M-VAVE Black Box.**

Open-source custom firmware for the M-VAVE Black Box (ANNBLACKBOX), built for guitar, bass and experimental sound processing. [**0.792 ms from analog input to analog output**](#ll-modular-engine) in a hardware test with three effects active at 48 kHz.

**48 kHz · LL Modular Engine · LLFX · Legacy & Modern**

[**COMPUTE website**](https://alexknip-volgastimme.github.io/compute.html) · [**Install / migrate**](https://alexknip-volgastimme.github.io/compute-blackbox/) · [**Sound Editor**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [**Library**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [**Copilot**](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#copilot) · [**Chocolate Editor**](https://alexknip-volgastimme.github.io/compute-blackbox/chocolate.html) · [**Restore guide**](docs/RESTORE-STOCK.md)

<p align="center">
  <img src="docs/screenshots/compute-hero.webp" width="560" alt="PITSCHMASCHINE on the COMPUTE pedal in sequence mode" />
</p>

<p align="center"><sub>Photo-based illustration of COMPUTE on the Black Box.</sub></p>

Choose from 125 independently installable LLFX modules. Turn a guitar or bass into a spectral or granular instrument, sequence pitch shifts live, or build a rig around measured analog pedals, amplifiers, cabinets and bucket-brigade modulation. [Explore the effects](#selected-effects) · [Circuit Profiling](#circuit-profiling)

**We don’t have factory presets yet.** We’re a small workshop, building COMPUTE one effect at a time. You can play it today, build your own rigs and save them in 40 preset slots. We’re improving the firmware and effects every day. There’s no date yet for a factory bank. The optional Basic Pack installs 48 effects to build with.

[**TRY DEMO EDITOR**](https://alexknip-volgastimme.github.io/compute-blackbox/demo.html) — explore the editor and LLFX library with a virtual pedal. No hardware or audio processing required.

## Current development release

**COMPUTE 0.8.1** is the recommended firmware for Legacy and Modern. LLFX UI 3 lets multiple pedal menus open the same parameter. It saves one approved Bluetooth pairing across power cycles and improves Windows editor reconnection. LLFX updates can be saved to the library when the active preset leaves too little SRAM for a hot replacement. The pedal shows four scene squares and a red dot for unsaved edits. **Recall Scene** starts on A by default, or remembers the last scene for each preset. **Live FSW** can switch scenes or presets, including modes that change when a BLE MIDI controller connects. [Changelog](CHANGELOG.md) · [Panel captures](docs/evidence/075/README.md) · [RF calibration notes](docs/M9-BLE.md#076-ble-rf-calibration)

Sound Editor and Copilot require **0.8.0-alpha or newer** over USB and Bluetooth. The installer defaults to 0.8.1 and selects the Legacy or Modern package automatically. [Archived firmware](web/firmware-archive.js)

[**Try 0.8.2-dma**](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.8.2-dma) is an opt-in Adaptive DMA experiment for both profiles. If the buffer jumps, keep the pedal powered, connect the [Sound Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) over USB and choose **Settings → Diagnostics → Copy Diagnostics**. The report keeps the last rise separately from the current graph. [Measurements and limitations](docs/evidence/082-dma/README.md) · [Return to 0.8.1](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.8.1)

**Back up before updating.** For an in-place LIB5 update leave **Clean install** off and uncheck **Install basic modules**. Keep the original backup for recovery. Older firmware may reject an entire group of eight presets containing a new route or LLP5 MIDI assignments. [Recommended firmware · 0.8.1](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.8.1)

The installer checks whether the update can keep user data. **Clean Install** erases user data after confirmation and needs no backup folder. Keep the tab open to resume an interrupted installation. **Install basic modules** is selected by default. Clear it to keep your installed effects during an update. [Open the installer](https://alexknip-volgastimme.github.io/compute-blackbox/)

Recent LLFX additions include the new [OCTAVER](modules/pedal-effects/OCTAVER.md), [CABINET](modules/pedal-effects/cabinet/README.md), measured [MUFF PRO](modules/pedal-effects/MUFF-PRO.md), [HARMONIK FUZZ](modules/pedal-effects/harmonik-fuzz/README.md) and [MISTRESS](modules/pedal-effects/ELADY.md), plus independent dry levels on FET COMP and OPTO COMP. Modules can be updated separately from firmware.

Recent milestones:

- **Circuit Profiling:** measured pedal, amplifier and modulation models, including AMPERE DISTORTION, MUFF PRO, HARMONIK FUZZ, TOMMY OD, RED LLAMA, JVM AMP, CHORUS BBD and MISTRESS. [Modeling and hardware calibration](#circuit-profiling)
- **Performance MIDI:** global commands, expression mapping to effect parameters and per-effect foot control, with ready-made Chocolate and Chocolate Plus templates. [MIDI guide](docs/MIDI-CONTROL.md)
- **Master EQ:** three selectable global output EQ settings, independent of the installed effect chain. [Controls](#master-eq)
- **Packed library (LIB5):** shared sectors for small objects and smaller CAB Short memory leases. [LIB5 layout and recovery](docs/LIB5.md)
- **Dual-core LLFX:** optional CPU1 analysis or synthesis (SPL2), synchronous CPU0 processing and per-mode minimum DMA declarations. Modules can use the appropriate execution profile without changing DSP ABI 1.4.
- **Audio continuity:** improved graph publication, deadline-aware adaptive DMA, USB Audio reservation handling, bounded recovery and soft-mute transitions. Heavy graphs still require a suitable DMA size; hardware stress qualification continues. [USB routing](docs/LLP.md#usb-audio) · [DMA measurements](docs/evidence/071-usbdma/README.md)
- **Redesigned controls:** four visible parameter rows, scrolling and nested menus, a dedicated SETUP page, compact sequencers and shared functional groups in the responsive editor.
- **Direct access in 0.7.0-midi** — FX, AMP, MOD, DLY, REV and CAB cycle through their assigned LLFX categories. A manual Panel Buttons assignment selects one instance instead.
- **Migration Tool:** browser-based installation, stock restoration, full backups and backup restoration. V20 ↔ V23 boot-layout migration is now physically verified on the owner's pedal, including the 009 workflow without a pre-existing backup.

## Install, migrate and return to stock

Open the [COMPUTE installer and Migration Tool](https://alexknip-volgastimme.github.io/compute-blackbox/) in desktop Chrome or Edge, connect the pedal via USB and grant MIDI/SysEx access.

| Action | Purpose |
| --- | --- |
| **Install COMPUTE** | Install or update the appropriate COMPUTE build. |
| **Restore Stock** | Restore original Black Box V20 or V23, including its 20 amplifiers, 20 cabinets and 80 presets. Change the boot layout when the selected target requires it. |
| **Full Backup** | Save a verified device snapshot to a private local folder. |
| **Restore Backup** | Restore a compatible snapshot of your own pedal. |

The tool detects responding devices even when the MIDI port name differs. Manual input/output selection is available if automatic identification is ambiguous or unsuccessful. The protocol ID and actual Flash layout, not the USB name alone, determine compatibility.

The current Migration Tool 009 creates the necessary backup during ordinary Restore Stock; you do not need an old COMPUTE backup to migrate a factory pedal. When direct Flash reading is unavailable, the snapshot is marked **staged**, because it already contains temporary service data. Keep these files private and follow the Resume instructions if a transfer is interrupted.

Original factory packages are obtained from their original sources; if the browser blocks automatic retrieval, the installer requests the missing files locally. The vendor firmware is not redistributed.

**Physical results, 15 December 2026:**

| Route | Result on the owner's Black Box |
| --- | --- |
| COMPUTE 0.4.0 → V20 → OpenPocket → COMPUTE 0.4.0 | Passed; the V20 bank was verified against M-EFCS. |
| COMPUTE Legacy → V23 (SPL change) | Passed in 122.1 s; all 120 factory sounds matched. |
| Stock V23 → V20 (SPL change) | Passed in 76.9 s; all 120 factory sounds matched. |
| V20 ↔ V23, Migration Tool 009, without an old backup | Both directions passed in a subsequent owner-reported physical test. |

These results establish boot and factory-bank verification on one physical Black Box; they are not a guarantee of every hardware revision, of analog audio or Bluetooth performance, or of recovery after arbitrary power loss. Direct COMPUTE → OpenPocket with the third-party installer is not supported; restore stock V20 first.

[**Restore guide and compatibility routes**](docs/RESTORE-STOCK.md) · [Migration engineering notes](docs/MIGRATION-ENGINEERING.md) · [Offline ROM recovery](docs/RECOVERY.md)

## Play it on the pedal

- Use up to 16 effect slots in series or create a parallel branch within the chain. Hold PARA on an effect and choose **Insert before → SPLIT**; tap **MERGE** to adjust the branch balance. DSP and memory determine actual capacity.
- Store 40 named, color-coded presets with four performance scenes (A/B/C/D). Scenes share routing and parameter settings while independently enabling or bypassing effects.
- Recall and edit sounds without a computer. The pedal opens on CHAIN by default. Tap HOME for LIVE or double-tap for Presets. Short taps on the six effect keys cycle through their categories. Hold the open effect's key for 0.7 s to toggle bypass and keep holding to 1.4 s to open **Replace FX**. MOD waits for release so it can also work as Shift. On CHAIN, the longer hold opens replacement directly.
- Choose scene or preset navigation for LIVE footswitches. Assign external MIDI commands globally, map an expression pedal to one or more parameters, and control effect-specific hold, latch and ramp functions. [MIDI guide](docs/MIDI-CONTROL.md)
- Use master BPM, tap tempo, attack-based Auto Tap, MIDI Clock, rhythmic divisions, retrigger and module-specific momentary/hold gestures.
- Recall individual module settings with LLFX micro presets; LLP presets store the entire rig.

<p align="center">
  <img src="docs/evidence/0.4.7/ritmik-eq.png" width="180" alt="RITMIK AMP inline equalizer on the pedal" />
  <img src="docs/evidence/0.4.6/sequence.png" width="180" alt="PITSCHMASCHINE sequencer on the pedal" />
  <img src="docs/evidence/0.4.6/setup1.png" width="180" alt="STRECKWERK SETUP page" />
</p>

<p align="center"><sub>240 × 240 LCD renderer captures from the UI 2 development series.</sub></p>

[Player's guide: controls, presets, scenes and MIDI](docs/LLP.md)

## Sound Editor

Edit the complete signal chain, presets, scene assignments, tempo and LLFX parameters in the browser. The pedal and editor use the same declarative controls; the editor presents functional groups openly, including on mobile, instead of duplicating nested pedal menus. The Library handles module installation, updates and removal, as well as compatible IR and NAM resources. Memory shows how the library space is used. **Copilot** is a dedicated performance view.

<p align="center">
  <a href="docs/evidence/0.4.6/pitschmaschine-desktop.png"><img src="docs/evidence/0.4.6/pitschmaschine-desktop.png" width="720" alt="Updated COMPUTE Sound Editor showing grouped PITSCHMASCHINE controls and a compact pitch sequencer" /></a>
</p>

<p align="center"><sub>Actual Chromium UI capture, COMPUTE 0.4.6. <a href="docs/evidence/0.4.6/pitschmaschine-scroll.png">Mobile view</a> · <a href="docs/evidence/0.4.7/">Pedal UI polish</a>.</sub></p>

[Sound Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [Library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [Copilot](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#copilot)

### Connecting the editor

Use desktop Chrome or Edge with USB MIDI and SysEx permission for installation and recovery. Windows and macOS expose these APIs in compatible browsers. For wireless editing, set the pedal to **Bluetooth → Device**, open the HTTPS editor, select **Bluetooth → Connect**, choose COMPUTE, accept the system pairing prompt if shown and confirm access on the pedal.

- Try Chrome on Android or Chrome / Edge on Windows. The Android first-connection timeout is under investigation. Both USB and Bluetooth on macOS need hardware verification.
- On iPhone or iPad, open the editor inside [Bluefy](https://apps.apple.com/app/id1492822055), or enable [beacio](https://beacio.com/) in Safari Extensions and grant access for this site. Reload the page and follow the same Bluetooth steps. Both routes are experimental. Safari alone lacks Web Bluetooth.
- Copy **Settings → Diagnostics → Bluetooth Connection Log** before reloading, even if connection failed. [Bluetooth procedure and diagnostics](docs/BLE-FIRST-CONNECTION.md)

### Chocolate Editor

The standalone [Chocolate Editor](https://alexknip-volgastimme.github.io/compute-blackbox/chocolate.html) configures **M-VAVE Chocolate** (FootCtrl_030/031, experimental) and **Chocolate Plus** (FootCtrlPlus_016, mode **U**) over USB in Chrome or Edge. The **Performance** template puts previous and next scene on A and B and two effect footswitches on C and D. **Scenes** selects scenes A–D directly. **Presets** gives you previous and next preset, tap tempo and tuner.

Edit templates offline and save projects as JSON. The editor backs up the controller before writing and verifies the entire image afterwards. Plus also supports CubeSuite `.fcp` files.

Set **Global Settings → Default Page → Live** and **Live FSW → Presets**. Use **Scenes** on Chocolate, channel 1 on both devices. Black Box steps through saved presets while A–D select scenes. Updates preserve your saved global commands, including Off. Choose **Restore MIDI Defaults** in the editor’s MIDI settings to apply the factory map to an existing installation. Hardware verification is still in progress. [Connection, templates and matching MIDI defaults](docs/CHOCOLATE.md)

## LLFX · the effects library

LLFX is a native executable effects format, not a collection of fixed presets or a model-capture format. Each module supplies DSP code, instance state, parameters and UI descriptors. Modules install and update independently of firmware.

The [active catalog](web/modules/catalog.json) has 127 entries, spanning original COMPUTE designs, measurement-driven circuit models and adaptations of other open-source projects. The [Basic Pack](web/basic/manifest.json) contains 48 native COMPUTE modules. Uncheck **Install basic modules** during updates to keep your installed module collection.

**[PLATFORM](modules/pedal-effects/platform.c)** — An ideal clean amp for both external pedals and COMPUTE’s built-in effects. Choose from three tone stacks and dial in just enough gain to reach the edge of breakup. Switch on Jazz to keep the EQ and bypass the nonlinear stages.

### AMP MODELING

Hardware-based models of the [Marshall JVM](modules/pedal-effects/jvm-od1.c), [Mesa/Boogie Dual Rectifier](modules/pedal-effects/blackmesa.c), [Peavey 5150](modules/pedal-effects/pv52.c) and [Bogner Ecstasy](modules/pedal-effects/xtc.c) capture the character of their preamp channels and power stages.

### Circuit Profiling

We use circuit diagrams and measurements of real hardware to build compact, adjustable models. The fitting happens offline. The pedal runs the resulting DSP directly, so you can turn the controls while you play.

**AMPERE DISTORTION** — A measurement-based model of a one-off, hand-built distortion pedal. Its asymmetric clipping and response to picking dynamics follow the original circuit.

**[MUFF PRO v6](modules/pedal-effects/MUFF-PRO.md)** — Based on a modified Sovtek Big Muff, with two interacting clipping stages, a measured RAT-style filter, optional Sovtek tone stack and a separate dry blend.

**[HARMONIK FUZZ v2](modules/pedal-effects/harmonik-fuzz/README.md)** — A measured model of a hand-built, four-knob Harmonic Percolator-derived fuzz. Coupled nonlinear stages capture its asymmetric drive and overload recovery.

**[MISTRESS](modules/pedal-effects/ELADY.md)** — Based on measurements of an analog flanger pedal, with swept delay and feedback, fixed Filter mode, a manual delay offset and optional stereo processing.

**[CHORUS BBD](modules/pedal-effects/chorus-bbd.c)** — Based on measurements of a hand-built bucket-brigade chorus. The model follows its uneven delay sweep and the loss of high frequencies at longer delay times. Optional stereo expansion extends the original mono circuit.

**[Tommy OD v3](modules/pedal-effects/tommy-od/)** keeps the measured 2N7000 and 1N914 modes of a modified Timmy. The custom 1N34A germanium mode now approaches the original silicon level. Stereo Dry Mix reaches +6.02 dB at 200.

**RED LLAMA** — A native circuit model of the CMOS-based Red Llama overdrive, fitted and tested against published measurements of a physical Musikding DIY clone. Version 2 uses 2× oversampling for both nonlinear stages.

The LLFX SDK provides a measured Black Box voltage reference of **1.62 V peak at digital full scale** for circuit models, so the analog input level and modeled circuit thresholds use a common scale. [Black Box voltage calibration](sdk/llfx/GAIN-STAGING.md#black-box-voltage-calibration)

[Drive Profiler source and methodology](https://github.com/alexknip-volgastimme/drive-profiler) · [Ampere Distortion source](modules/pedal-effects/ampere-distortion/) · [Tommy OD source](modules/pedal-effects/tommy-od/) · [RED LLAMA source](modules/pedal-effects/red-llama.c)

### Selected effects

| Module | Instrument or effect |
| --- | --- |
| [PITSCHMASCHINE](modules/pedal-effects/pitschmaschine/) | Polyphonic or classic monophonic pitch shifting, an editable pitch sequencer and foot-controlled gliss. |
| [OCTAVER](modules/pedal-effects/OCTAVER.md) | New monophonic period tracker and synthesized octave voices (−2, −1, +1), with a BASS range down to A0 (27.5 Hz). |
| [POLY24](modules/pedal-effects/POLY24.md) | Experimental 24-band waveshaping and approximate resynthesis with oscillatory release, drift and resonant filtering. |
| [SPEKTRALMASCHINE](modules/pedal-effects/SPEKTRALMASCHINE.md) | Experimental additive spectrum resynthesis with up to 32 partials, spectral glide, moving stereo positions and hold. |
| [NEBELMASCHINE](modules/pedal-effects/nebelmaschine/) | Up to 48 overlapping grains, stereo processing, freeze and regenerative feedback. |
| [STRECKWERK](modules/pedal-effects/streckwerk/) | Attack-triggered loops and granular time stretching. |
| [GLITSCHMASCHINE](modules/pedal-effects/glitschmaschine/) / [STUTTER](modules/pedal-effects/stutter/) | Glitch, freeze and stutter for live rhythmic audio processing. |
| [REPEAT](modules/pedal-effects/repeat.md) | Foot-controlled stereo repetition, grid variation, pitch, decay and automatic or momentary triggering. |
| [QUADRAMASCHINE](modules/pedal-effects/quadramaschine/) | Four pitch voices with individual interval, level and pan controls, shared harmony settings and per-voice distortion. |
| [PALINDROM DLY](modules/pedal-effects/PALINDROM-DLY.md) | Stereo reverse delay with RAW INPUT phrase retriggering and repeats that alternate direction. |
| [SCHWARZLOCH](modules/pedal-effects/schwarzloch/) | Modulated stereo Plate, Hall and Blackhole reverb on CPU0. Use MINIMAL with NAM and CAB IR Short. |
| [STIMMASCHINE](modules/pedal-effects/stimmaschine/) | External-input formant processing and attack-triggered TALK articulation. |
| [CHORUS ENSEMBLE](modules/pedal-effects/CHORUS-ENSEMBLE.md) / [ROTORMASCHINE](modules/pedal-effects/rotormaschine.c) | One- to six-voice chorus with DECOUPLE, and dual-rotor modulation with inertia and Doppler. |
| [CABINET](modules/pedal-effects/cabinet/README.md) | Eight guitar and bass cabinets, 50 fitted close-mic voices and optional stereo early room reflections, with no long IR convolution. |
| [ROTOVIBE](modules/pedal-effects/optical-vibe.json) / [MISTRESS](modules/pedal-effects/ELADY.md) | Optical Uni-Vibe-inspired modulation and a measured analog flanger. |
| [TRANSPOSE](modules/pedal-effects/transpose.json) | Polyphonic pitch transposition up or down an octave with attack control. |
| [MIC PRE](modules/pedal-effects/mic-pre.json) | Clean digital gain to +48 dB, SM58-oriented vocal EQ and compression. |
| [AMPERE DISTORTION](modules/pedal-effects/ampere-distortion/) / [MUFF PRO](modules/pedal-effects/MUFF-PRO.md) / [HARMONIK FUZZ](modules/pedal-effects/harmonik-fuzz/README.md) | Circuit models based on measurements of custom-built pedals. |
| [KENTAUR](modules/kentaur/) | Circuit-inspired drive. |
| [3 BAND EQ](modules/pedal-effects/eq/three-band-eq.json) | Stereo low and high shelves, tunable mid bell and output gain. MID FREQ and MID Q are on the second panel page. |
| [CAB IR](modules/pedal-effects/cab-ir/) / [NAM](modules/nam/) | Impulse convolution and experimental low-latency dual-core NAM (A2-Lite) with TONE3000 integration. |

FET COMP and OPTO COMP now have independent dry levels for parallel compression. More EQ, delay, modulation, reverbs and the LEGACY collection are also available. The catalog describes the available modules, not how many can run at once.

[LLFX highlights and catalog](https://alexknip-volgastimme.github.io/llfx.html) · [Browse and install LLFX](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) · [Module sources](modules/) · [LLFX SDK](sdk/llfx/README.md)

## LL Modular Engine

**Measured analog input-to-output latency as low as 0.792 ms with three active effects.**

Preliminary physical measurement: 38 samples at 48 kHz / DMA8 after subtracting the RME reference offset. All four test impulses returned the same delay. It is not a guarantee for other algorithms, chains or DMA settings.

| Layer | Role |
| --- | --- |
| Audio core | Native 48 kHz processing, direct routing, Smart Gate, tuner, Master volume and clipping diagnostics. |
| Synchronous DSP | CPU0 processes compatible LLFX on the current audio block, rather than queueing another block per effect. |
| CPU1 | Shared worker resources for wet effects, convolution tails, split processing and optional module-specific analysis or synthesis (SPL2). |
| DMA policy | MINIMAL adapts to the graph. FIXED offers 8, 16, 32, 64 or 128 frames. Modules may declare a static or mode-dependent minimum size. |
| LLFX runtime | Native executable modules, independent instances, metadata-driven controls, compatibility and resource/deadline admission. |
| LIB5 | Shared-sector packing for small objects, with 540 KiB of data pages before transaction reserve and packing overhead. |
| Performance | LLP, scenes, tempo, MIDI, micro presets and module footswitch services. |

DMA period, algorithmic latency and measured ADC-to-DAC latency are distinct. CPU1 resources are shared: NAM, long IR, wet workers and SPL2 may compete depending on the active graph. Not every combination is admissible. Per-preset overclock settings remain experimental.

[Architecture](docs/COMPUTE-SPEC.md) · [DMA recovery](docs/DMA-ADAPTIVE-RECOVERY.md) · [Minimum DMA](sdk/llfx/MINIMUM-DMA.md) · [SPL2](docs/LLFX-SPL2.md) · [Packed library (LIB5)](docs/LIB5.md) · [Bench measurements](docs/BENCH.md)

### Master EQ

Hold HOME, open **Global Settings**, then select **Master EQ**. Turn PARA to select **OFF** or slot **1–3**. Press PARA to leave the slot selector, then turn and press it to edit a band. Edits are audible as you turn. Choose **Save** or double-press HOME to store the three slots and the selected position using the regular Global save.

Master EQ applies to the physical stereo output after the chain and before Master volume. Its shelves are 120 Hz and 4 kHz. The mid bell ranges from 80 Hz to 6 kHz, with Q from 0.4 to 10. All three bands offer ±6 dB. The **3 BAND EQ** LLFX uses the same filters inside a chain and adds ±12 dB output gain.

### Models and impulses

Experimental dual-core Neural Amp Modeler (NAM) provides low-latency playback of compatible A2-Lite captures, with local import and TONE3000 integration. Shared hardware resources limit simultaneous use with certain spatial and spectral effects.

Import compatible local `.nam` / `.namb` captures in the editor or use **Browse TONE3000** from a NAM or CAB IR block. NAM requires the supported 48 kHz A2-Lite architecture; arbitrary NAM models are not supported. CAB IR uses installed impulses, with a 512-tap Short mode and a Long mode of up to 8192 taps.

Each imported NAM bank contains its own engine. Before replacing NAM DUAL v1–v4, [upgrade a full backup](modules/nam/README.md#upgrade-existing-banks) to keep captures, bank IDs and Micro Preset links.

TONE3000 downloads require its authorization flow. Imported resources and saved presets can be recalled offline. Powered by [TONE3000](https://www.tone3000.com). [API and integration terms](https://www.tone3000.com/api).

## Hardware compatibility and limitations

COMPUTE targets compatible AC791N M-VAVE Black Box units with 1 MiB NOR. Both Legacy (application at `0x4000`) and Modern (`0x6000`) COMPUTE packages are available from the same installer. The known stock V20 and V23 boot layouts can be migrated in both directions. Other factory versions (including V21/V22) may be recognized; writing requires a compatible verified boot layout and protocol. See the [route matrix](docs/RESTORE-STOCK.md#compatibility).

**Development preview, not a stable release.** Hardware testing of every route and the following subsystems remains open:

- **NAM:** activation, CPU1 resource contention and sustained playback. Some captures can report NAM needs CPU1; not all captures and graphs are supported.
- **MIDI and USB Audio:** full under-load timing, BLE pairing/reconnection, USB duplex, return mixing and failure recovery require further physical qualification.
- **DSP and UI:** sustained worst-case workloads, analog latency across chains, physical LCD/encoder response and radio coexistence are not all qualified.
- **Firmware recovery:** changing the boot layout is not power-loss atomic. Verified backups do not guarantee recovery if a damaged bootloader cannot expose MIDI or ROM. Keep USB/power connected throughout an update; use the [Restore guide](docs/RESTORE-STOCK.md) for normal migration and [ROM recovery](docs/RECOVERY.md) only for the engineering recovery path.

Report exact firmware version, hardware profile and diagnostic output rather than publishing a private NOR backup. See [roadmap](docs/ROADMAP.md) and [bench records](docs/BENCH.md).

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
| [Restore guide](docs/RESTORE-STOCK.md) / [Migration engineering](docs/MIGRATION-ENGINEERING.md) | Installation, stock migration, backups, compatibility and validation |
| [LLFX SDK](sdk/llfx/README.md) / [UI 2 controls](sdk/llfx/CONTROLS.md) | Module format, ABI, declarative controls and examples |
| [SPL1](sdk/llfx/SPL1.md) / [SPL2](docs/LLFX-SPL2.md) / [Minimum DMA](sdk/llfx/MINIMUM-DMA.md) | Split processing and module requirements |
| [COMPUMULATOR](docs/COMPUMULATOR.md) / [DSP profiling](docs/DSP-PROFILE.md) | Emulation, timing and resource measurements |
| [Roadmap](docs/ROADMAP.md) / [Development history](docs/DEVELOPMENT-STATE.md) / [Bench](docs/BENCH.md) | Development history and open validation |

## License and credits

COMPUTE is distributed under [GNU GPL v3](LICENSE). It builds on documented work from Pitschmaschine, EttoreBox, OpenPocket and other upstream projects; third-party components retain their applicable licenses and attributions. See [NOTICE](NOTICE.md) and [LICENSES](LICENSES/) for the full provenance, including vendor inputs.

Independent community firmware. Not an official M-VAVE product.

## Support VOLGASTIMME

**Support VOLGASTIMME** · <a href="https://t.me/tribute/app?startapp=dVJH">Tribute <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/telegram.svg" width="16" height="16" alt=""></a> · <a href="https://boosty.to/volgastimme/donate">Boosty <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/web.svg" width="16" height="16" alt=""></a>
