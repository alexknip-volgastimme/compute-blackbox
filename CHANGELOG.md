# COMPUTE changelog

## 0.8.3-fix

- RIGHT now remembers the scene and assignment from the first contact. A scene, preset or assignment change during debounce cancels the gesture, even if the contact bounces. Short LIVE presses still navigate on release and holds reach LLFX at 300 ms.
- The installer offers only [0.8.3-fix](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.8.3-fix) for Legacy and Modern. Both 0.8.3 builds support in-place updates with the installed library, settings and presets intact.

## 0.8.3

- In LIVE, a short RIGHT press navigates on release. At 300 ms a hold engages the assigned LLFX once and keeps the local contact active until release. The hold leaves the scene or preset in place.
- The release includes the Adaptive DMA fixes and USB diagnostics from 0.8.2-dma. Both Legacy and Modern support in-place LIB5 updates from 0.8.1 and 0.8.2-dma.
- The refreshed build restores the DMA16 fallback in the modeled overload during a DMA8 trial. The installer keeps user data by default when updating the first 0.8.3 build.

## 0.8.2-dma · experimental

- In MINIMAL, a synchronous edit that cannot start directly can remeasure smaller eligible buffers. A deferred check survives temporary contention. A continuing overload no longer triggers an immediate repeat of a known unsafe downshift.
- The USB editor shows DMA Diagnostics and includes the saved rise and latest recovery check in Copy Diagnostics. These records last until power loss or restart.
- Detailed scale and RF startup traces move to engineering builds. The USB report retains all three exception records per core. [Model evidence and hardware checks](docs/evidence/082-dma/README.md)

## 0.8.1

- LLFX UI 3 supports multiple panel placements for one control and switchable choice labels. The Sound Editor shows one widget per field.
- [QUADRAMASCHINE v1](modules/pedal-effects/quadramaschine/) adds shared detune, GLIDE and per-voice distortion. It uses a new ID. For older presets, install [v14](archive/llfx/quadramaschine/v14/INSTALL.md) separately.
- DSP ABI 1.4 and LIB5 storage are unchanged. Back up before updating. Remove UI 3 modules before rolling back to archived 0.8.0-alpha. Older firmware cannot load them.

## 0.7.9

- Preset recall can reclaim the outgoing graph's memory in a muted transition when both chains do not fit together. An image that exists only in RAM after a deferred update stays reserved for rollback.
- Bluetooth Diagnostics includes the latest preset recall fault and a snapshot of Master, DMA progress and sampled input and output PCM.

## 0.7.8

Withdrawn from public distribution. Replaced by 0.7.9.

- Library updates can succeed when there is too little executable or state SRAM to replace every active instance. The current preset keeps playing the previous version. The next successful preset load uses the library update.
- The Sound Editor lists deferred modules after Update All. If the same preset still needs more SRAM to reload, save any edits, switch to a lighter preset, then return to it.

## 0.7.7-memory · Experimental

[Flash, SRAM and audio measurements](docs/evidence/077-memory/README.md)

- The application uses 11,376 fewer bytes on Legacy and 11,360 fewer on Modern. The panel font now shares repeated rows. The updater reuses 1,536 bytes of transfer memory after audio and Bluetooth stop.
- The 0.7.6 RF calibration, LLFX ABI 1.4, DSP pools, LIB5 capacity and bootloaders are unchanged. Standard LIB5 updates work in both directions. Leave Clean install and Install basic modules unchecked to preserve existing data.
- 0.7.6 remains the recommended default. The new build awaits testing on the pedal.

## 0.7.6

- Bluetooth radio startup uses the PLL and TX/RX calibration introduced in 0.7.6-ble. Bluetooth Diagnostics reports the measured values and any factory fallback. [RF calibration and validation](docs/M9-BLE.md#076-ble-rf-calibration)
- Noise gate Threshold in the Sound Editor uses a slider with AUTO and the threshold in dBFS.

## 0.7.5

[Panel captures](docs/evidence/075/README.md)

- Outside LIVE, four squares replace the small preset and scene label in the status bar. The active scene uses its LIVE color. CHAIN keeps the large preset number.
- Holding the open effect's button toggles bypass once. On CHAIN, the longer hold opens **Replace FX**. A red dot marks unsaved edits in the status bar.
- **Replace FX** opens with **Replace** selected. Press PARA to confirm or turn to **Cancel** first. Other confirmation defaults are unchanged.
- The update keeps the existing audio engine, DMA policy, diagnostics, LIB5 layout and LLFX ABI 1.4. No clean install is required.

## 0.7.4

[Panel captures, memory and DMA8](docs/evidence/074/README.md)

- **Recall Scene** defaults to **Always A** on panel, editor and MIDI preset loads. **Last Used** remembers the scene for each preset independently of Keep Last State. Startup recovery still restores the working snapshot.
- **Live FSW** adds **Presets if Ext** and **Scenes if Ext**. The CHAIN and LIVE status bars show **MIDI** when BLE MIDI is ready in either role. LIVE shows the current short-press action.
- Sound Editor and backups support both settings. Existing Scenes and Presets choices remain valid. No clean install is required. Leave **Install basic modules** off to keep your effects.
- LCD fonts share identical scanlines. Flash layout, LLFX ABI 1.4 and DSP remain unchanged.

## 0.7.3

**Build 0d103ed3526a** clears the previous CHAIN number when using **New empty preset** in Sound Editor. The preset list and search use the VT323 navigation font. To update an earlier 0.7.3 installation, reinstall with **Clean install** and **Install basic modules** off.

[MIDI guide](docs/MIDI-CONTROL.md) · [Chocolate Editor](docs/CHOCOLATE.md)

- New installations and factory resets use channel 1, Scene Select CC16, Tap Tempo CC17, Scene Previous/Next CC20/21, Preset Previous/Next CC22/23 and Tuner CC24. CC11, CC18 and CC19 are free for local assignments. Existing maps retain disabled commands. **Restore MIDI Defaults** applies the map on demand.
- **Global Settings → LIVE FSW** defaults to **SCENES**. Choose **PRESETS** for short footswitch presses to follow CHAIN recall and confirmation settings while staying in LIVE. The sound editor can read and save both Default Page and Live FSW.
- The USB Chocolate Editor supports Chocolate Plus 016 and experimental Chocolate 030/031. Scenes, Performance and Presets work as single groups. All is available on Plus. Each session backs up before writing and verifies the complete configuration.
- The optional **Basic Pack** now has [40 modules](web/basic/manifest.json). Added MASS DISTORTION, MEGADRIVE, RED LLAMA, JVM AMP, PLATFORM, CABINET, OCTAVER, POLYPITCH, TRANSPOSE, CHORUS BBD, ROTOVIBE, HALL, FLÜRESCENT MICRO and MIC PRE. COMPUTRESSOR, TRIANGLE MUFF, RITMIK AMP and CAB OPEN remain available in the full library.

For an in-place LIB5 update, back up first and leave **Clean install** and **Install basic modules** off to keep your collection. Replacing the pack can leave references to missing effects in existing presets. Reinstall those effects from the library. LLFX ABI 1.4, SDK, DSP and the preset format are unchanged.
