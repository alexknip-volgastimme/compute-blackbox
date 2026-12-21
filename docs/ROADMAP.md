# COMPUTE — current state and roadmap

COMPUTE has evolved from a direct digital audio experiment into a 48 kHz modular pedal platform. This status distinguishes functionality present in current source and published packages from software acceptance, physical qualification and release readiness. The milestone numbers below are development history, not a statement that every earlier physical exit criterion has passed.

## Current release · 0.7.4

The installer defaults to COMPUTE [0.7.4](../CHANGELOG.md) for Legacy and Modern and also offers 0.5.2-dma3. The [MIDI guide](MIDI-CONTROL.md) covers global commands, assignments and virtual footswitches. Earlier builds remain archived for recovery. The [dma3 branch](https://github.com/alexknip-volgastimme/compute-blackbox/tree/experiment/0.5.2-dma3) uses RAW INPUT to trigger DUCK. [SPEKTRALMASCHINE v17](../modules/pedal-effects/SPEKTRALMASCHINE.md) retains 20% DRY at maximum depth. Targeted COMPUMULATOR strict tests cover DMA admission and Master EQ under load. Physical timing, audio and migration checks remain pending. Updating between compatible LIB5 builds preserves user data. Moving between LIB4 and LIB5 requires Clean Install. [Release evidence](DMA-0.5.2.md) · [Storage and rollback](LIB5.md)

## Historical M8 development snapshot · 2026-12-01

As of 2026-12-01, the firmware version string is 0.2.2 and the installer defaults to `m8-nam-diag-01`. This is a pre-alpha development build, not a stable release. See [the catalog](../web/catalog.js) for the changing list of exact build IDs and [handoff](HANDOFF.md) for diagnostic context.

| Area | Present in current source / packages | Remaining work |
| --- | --- | --- |
| Audio core | Native 48 kHz route, Master, CLIP, Smart Gate, tuner, fixed DMA8/16/32/64/128 and MINIMAL policy | Calibrated analog latency; sustained worst-case deadline and fault measurements on hardware |
| Graph and LLFX | Native executable loader, flash library, independent instances, serial slots and stereo Split/Merge, extended controls, micro presets | More resource/admission and interruption testing; document supported combinations |
| Multicore | CPU1 wet workers, SPL1 cabinet tail and experimental NAM layer split | Physical worker stability, resource contention, tail and recovery cases |
| Live performance | 40 presets, A–D bypass scenes, preset colors, tempo, tap/Auto Tap, MIDI clock, PC/CC, momentary/retrigger | Extended live sessions, persistence and regression checks |
| Browser | Firmware installer, shared basic module kit, backups/restore/clear, editor, Copilot, LLP exchange, online catalog | Finish editor and Copilot workflows and interface; stabilize browser/device communication; verify update/rollback/restore on supported hardware and browser combinations |
| Effects | Algorithmic amp/drive/cab, modulation, dynamics, EQ, pitch and sequencing, granular/glitch, reverb, synth/formant effects; imported A2-Lite NAM and IR | Sound, gain and peak load validation; NAM CPU1 activation issue |
| Connectivity | USB MIDI and experimental USB Audio / ASRC / reamp, 44.1/48 kHz host paths | Full USB MIDI and BLE MIDI qualification; sustained USB Audio duplex and reamp testing; recovery and coexistence under load |
| Developer tools | LLFX SDK, host tests, COMPUMULATOR | Maintain reproducible examples and distinguish emulator timing from measured pedal timing |

## Installer migration · physical evidence 2026-12-15

- **PASS (Legacy, one physical pedal):** COMPUTE 0.4.0 → stock V20, all 120 factory sounds matched M-EFCS (122.7 s); stock V20 → OpenPocket; OpenPocket → COMPUTE 0.4.0 despite an unknown installed-version display.
- **Supported exit to OpenPocket:** restore stock V20, then use the OpenPocket installer. A direct third-party installation over COMPUTE is not a COMPUTE release gate.
- **Open:** direct V20 → COMPUTE as a separate hardware run, Modern V23 → COMPUTE Modern → V23, V22, other third-party variants and the remaining physical backup/restore and connectivity tests.
- **PASS (boot-layout change):** owner reports COMPUTE Legacy → V23 (122.1 s) and V23 → V20 (76.9 s); both targets answered and all 120 sounds matched M-EFCS. The earlier factory return required a prior direct archive. The owner then confirmed V20 ↔ V23 on Migration Tool 009 without an old backup. Independent recovery from arbitrary SPL-write interruptions is still open.

[Operator report and recovery routes](RESTORE-STOCK.md#physical-tests).

## Outstanding stability and validation

The following four areas are explicitly **not yet release-ready**. Implementation or successful host/emulator tests do not constitute complete physical hardware validation.

| Subsystem | Open release gate |
| --- | --- |
| NAM | Stabilize capture activation and playback, CPU1 admission, repeatable preset recall and sustained operation. |
| USB MIDI | Complete end-to-end control, clock, timing, reconnect and under-load reliability testing. |
| BLE MIDI | Complete implementation/qualification as needed, pairing, reconnect, timing and coexistence with DSP and USB. |
| USB Audio | Stabilize and qualify capture, playback, full-duplex streaming and reamping at supported host rates, including recovery and MIDI coexistence. |

## Current work

1. **Diagnose NAM CPU1 admission and runtime failures.** The current diagnostic build exposes boot handshake, route attempt, worker/mailbox and exception information. Some captures are rejected even in empty presets. Keep hard admission failures intact while investigating. Follow the [NAM diagnostic procedure](../modules/nam/README.md#cpu1-diagnostic-build).
2. **Qualify the normal playing workflow.** Test saved presets and all scenes, module replacement and micro presets, tap/Auto Tap, PITSCHMASCHINE momentary operation and STIMMASCHINE input attacks, with realistic chains.
3. **Establish supportable latency and resource limits.** Measure direct analog path and selected loaded graphs, not just DMA period. Record IRQ peaks, faults, worker misses, clock and sample-rate conditions. Test MINIMAL, fixed sizes and experimental overclock separately.
4. **Validate installation and connectivity.** Back up, restore, update and recover on the supported layout. Complete end-to-end USB MIDI and BLE MIDI validation, including clock, reconnection and coexistence. Run sustained USB capture/playback/reamp with MIDI and the LCD active.
5. **Prepare a public release.** Publish an identified package and compatibility/known-issues guide only after evidence supports the stated claims. Keep experimental packages available for development, clearly labeled.

## Historical milestone map

The original development path and acceptance requirements are retained below. Later implementation does not retroactively close an unmeasured physical gate.

### Original milestone exit criteria

| Milestone | Deliverable |
|---|---|
| M0 · Foundation | A developer can reproduce an installable Black Box firmware package with documented source and licenses. |
| M1 · Direct sound | Plug in and play through RAW THRU. Master adjusts volume smoothly, passes unity at 50% and indicates actual output clipping. |
| M2 · Adaptive latency | Activation chooses a compatible buffer size with measured headroom. Only qualified workloads enter the supported table. Formal exit is OPEN. |
| M3 · Core services | Operate the gate, tune silently with the footswitches and resume playing. Windows exposes both USB audio directions, 48 kHz audio passes both ways and USB-MIDI remains available. |
| M4 · Routing | Hear a live signal through a graph with serial and parallel routes. Two instances can have independent settings and a raw-input analyzer can observe the original guitar. |
| M5 · LLFX runtime and pedal controls | Load a separately built KENTAUR without reflashing firmware. Edit GAIN, TREBLE, LEVEL and MIX with PARA and toggle the selected instance by foot. Publish the ABI and the SDK example used to build the module. |
| M6 · Module storage | Install or remove a module in flash. Installed modules survive restart and an interrupted install preserves the last valid catalog and firmware. |
| M7 · Presets | Save a sound and recall its routing, parameters and MIDI mappings. A missing effect remains identifiable and retains its settings. |
| M8 · Web editor | Install a local or catalog effect, edit its parameters and recall the saved sound from the browser. |
| M9 · BLE and MIDI | Control the pedal over BLE-MIDI while USB Audio runs without interruption or overload. |
| M10 · Effects | Add Chorus, Digital Delay and the raw-input MIDI Tracker. They exercise shared code, independent settings, delay memory and MIDI output. |
| M11 · NAM and IR | Install an A2-Lite model engine and cabinet IR processing as modules. Their inactive states leave Core DSP memory available. |
| M12 · Release | Ship the installer, SDK, supported configurations and known limits. Verify the compatibility, update safety and performance claims made for that release. |

The five clean starts belong to the 44.1 kHz / DMA64 baseline. The three 48 kHz RAW THRU trials and the 2.000 ms relative DMA64-to-DMA16 difference are recorded once in the bench history. Formal M2 qualification and absolute analog latency remain OPEN. Reopen the relevant measurement when a change, observed failure or support claim depends on it. [Physical evidence](BENCH.md#reported-pedal-results-and-deferred-continuity-test)
