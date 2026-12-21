# COMPUTE 0.7.0-midi

[Installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.0-midi) · [Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [MIDI and Chocolate guide](../../MIDI-CONTROL.md) · [Packages and SHA-256](../../../web/firmware/0.7.0-midi/manifest.json)

## Pedal and editor

The firmware's display test renders these 240 × 240 frames. The bar beside the preset title follows the preset color and disappears as selection moves. The LLFX category keeps its own color.

| Preset selected | Effect selected | LIVE |
|---|---|---|
| ![Title focus](chain.png) | ![Slot status](serial.png) | ![Scene A](live.png) |

Chromium, 390 px viewport, simulated BLE pedal with one inverted assignment.

| Global commands | Preset assignment |
|---|---|
| ![Global MIDI card](global.png) | ![CC18 mapped to Gain](assignments.png) |

## Scope and compatibility

The recommended 0.6.3-ui manifest resolves to `99ea45924dcc`. It is an ancestor of the main baseline `7b07f7ba2c44`. There were no intervening firmware changes. The newer PLATFORM from main is used on both sides. The rebuilt Legacy baseline matched the deployed package SHA-256. The divergent DMA3 history already contributed the DMA epoch and NAM deadline checks, signed raw-input sidechain and attack protection, and the SPEKTRALMASCHINE dry floor through the 0.6 series. The experimental version and installer default stay on the recovery pair. No additional DSP changes were taken from that branch.

Both profiles use build `f37cecc2e6d6`, LIB5 and LLFX ABI 1.4. The optional [SDK declaration](../../../sdk/llfx/CONTROLS.md#optional-instance-footswitch-over-midi) appends two parameter descriptors. The host routes switch edges in the foreground. The audio callback keeps its existing inputs and deadlines. The [preset extension](../../LLP.md#global-midi-and-llp5) uses existing NOR sectors.

Updated in the 123-module library and in the Basic Pack where applicable: ROTOVIBE v3, ROTORMASCHINE v8, GLITSCHMASCHINE v10, STRECKWERK v13, NEBELMASCHINE v16, MIDIMASCHINE v5, PITSCHMASCHINE v14, SPEKTRALMASCHINE v17, FLÜRESCENT MICRO v2, REPEAT v3 and PAD v3. Previous binaries remain available to older connected firmware. A firmware update alone leaves installed LLFX at their existing versions.

## Memory

Measured from the linked sections. SRAM includes the reserved LLFX pool. Flash is the application payload before packaging.

| Bytes | 0.6.3-ui | 0.7.0-midi | Change |
|---|---:|---:|---:|
| Static SRAM, both profiles | 407680 | 408112 | +432 |
| LLFX pool within SRAM | 253952 | 253952 | 0 |
| Application Flash | 263660 | 265684 | +2024 |
| Legacy slot free | 12628 | 10604 | −2024 |
| Modern slot free | 4436 | 2412 | −2024 |

## Checks

COMPUMULATOR strict, Legacy at fixed DMA8, 48 kHz, overclock off, 12000 frames per run. Each row uses the same PLATFORM binary and input on both builds. PCM output hashes matched for each pair. The CPU percentages measure the CPU0 audio interrupt. These are simulator measurements.

| PLATFORM mode | Latency in samples | CPU0 before → after | Peak µs before → after |
|---|---:|---:|---:|
| Native | 0 | 8.8207% → 8.8085% | 22.12 → 17.23 |
| 2× | 5 | 10.7481% → 10.7340% | 24.18 → 20.44 |
| Jazz | 0 | 7.0695% → 7.0427% | 19.18 → 14.19 |

- [MIDI scenario](../../../tests/midi_controls_compumulator.py) on both packages at DMA8. Two ROTOVIBE instances receive separate CC18/19 press and release events. CC21 moves two parameters in opposite directions. CC16 selects D. Peak 20.25 µs on Legacy and 20.21 µs on Modern, no missed blocks or DMA gaps. A second scenario migrates channel 3 and CC48 from LLP2 and reboots with a different preset default.
- [Dynamic latency](../../../tests/dynamic_latency.py) covers live changes, separate instances, older binaries and parallel NAM alignment. The Master EQ persistence scenario exercises the shared journal across reboots.
- Host checks cover direct scene selection, previous/next across all 40 presets, Program Change, Tap, Tuner, shared CCs, DIRECT and TOGGLE, local contact overlap and disconnects. NOR checks cover LLW1 recovery after an interrupted write, LLP5 import/export, backups and restoration.
- Chromium tests cover USB and fragmented BLE editor sessions, revision notifications, Learn, assignment editing and ROTOVIBE SETUP. Package checks cover both models, OTA from 0.6.3-ui and DMA3, rollback to DMA3 and the library inventory. DSP checks were targeted.
- Physical acceptance remains open. Test the update on each hardware profile with a backup. Check USB editor plus BLE controller, both Chocolate layouts, physical and MIDI holds together, disconnect and reconnect, save and power cycle. Verify screen readability, switch timing, audio and DMA8 headroom under load.
