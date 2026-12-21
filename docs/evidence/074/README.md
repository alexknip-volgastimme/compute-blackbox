# COMPUTE 0.7.4 · Scene recall and LIVE switching

[Installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.4) · [MIDI guide](../../MIDI-CONTROL.md) · [Package SHA-256 values](../../../web/firmware/0.7.4/manifest.json)

## Panel model

These are 240 × 240 RGB565 frames from the production LCD renderer on the host. The last two frames show the same preset and scene with **PRESETS IF EXT** selected.

| CHAIN with BLE MIDI | LIVE FSW | RECALL SCENE |
| --- | --- | --- |
| ![Yellow MIDI beside DMA](ui-chain-midi.png) | ![Conditional footswitch mode](ui-fsw-ext.png) | ![Default scene recall](ui-global-recall.png) |

| LIVE with BLE MIDI | LIVE after disconnect |
| --- | --- |
| ![MIDI and PRESET](ui-live-midi.png) | ![SCENE](ui-live-disconnected.png) |

The host tests exercise all eight combinations of mode and readiness, actual short presses, confirmation modes, scene selection by MIDI, Save As, working snapshot recovery, an editor-only subscription and cold startup with the radio off. The source preset retains its sound when Save As commits a pending Last Used scene.

## Linked images

The baseline is the published 0.7.3 pair from `0d103ed3526a`. Both local baseline packages matched the published bytes. Its commit is an ancestor of `0103d69`, the main branch before this change. Later main changes covered publication and web UI. The experimental DMA branches stay separate. Both new images use `9289aecb37cb`, LIB5 and LLFX ABI 1.4.

| Bytes | 0.7.3 | 0.7.4 | Change |
| --- | ---: | ---: | ---: |
| Legacy app | 267,776 | 263,728 | −4,048 |
| Modern app | 267,776 | 263,728 | −4,048 |
| Legacy free XIP | 8,512 | 12,560 | +4,048 |
| Modern free XIP | 320 | 4,368 | +4,048 |
| SRAM sections per profile | 408,096 | 408,112 | +16 |
| Legacy FWSC | 303,941 | 303,941 | 0 |
| Modern FWSC | 303,940 | 303,940 | 0 |

The app includes .text plus the Flash copies of .ram_text and .data. FWSC carries a padded slot. The SRAM total includes .ram_text, .fx_pool, .fx_states, .ble, .data, .bss and .noinit. Only .bss grew, from 98,032 to 98,048 bytes. The total excludes dynamic stack usage.

The maps and ELF symbols show four linked font bitmaps. Small, Medium, Name and XL together occupied 9,581 bytes. Their data now uses 4,904 bytes plus 115 bytes of shared row indices. All glyph pixels matched the prior raster. Fourteen of the fifteen pre-existing panel captures were identical. The Global Settings list now includes Recall Scene. The unused DMA font and an unreferenced color blend helper were removed from the sources. Neither was present in the old ELF, so neither counts towards the savings. The linker already discards unreferenced sections. No audio code, DSP pool, diagnostic pages or Flash partitions were removed.

## Short DMA8 comparison

COMPUMULATOR strict mode ran the Legacy images with the same 48 kHz probe, 360 MHz clock, two published ROTOVIBE modules and the control events from [the MIDI test](../../../tests/midi_controls_compumulator.py). Each run covers 12,000 frames and 1,500 interrupts.

| Modeled metric | 0.7.3 | 0.7.4 |
| --- | ---: | ---: |
| CPU0 IRQ peak | 30.07 µs | 25.15 µs |
| Minimum slack | 136.60 µs | 141.51 µs |
| CPU0 IRQ load | 9.583% | 9.548% |
| CPU1 scheduled | 1.933% | 1.929% |
| Impulse latency | 16 frames | 16 frames |
| Late / overwritten blocks / DMA gap frames | 0 / 0 / 0 | 0 / 0 / 0 |

Both cases stayed at DMA8 and reached scene D with the expected controls. The input was identical. Output PCM first differed at frame 7,844 following CC21 release at frame 7,800. Repeated runs reproduced each version exactly. A finer trace moved the release four frames later on both images and reproduced the same two output files, byte for byte. The first instance reflected the new value at frame 7,824 on both builds. For the second instance the change appeared at 7,824 on 0.7.3 and 7,826 on 0.7.4, crossing a DMA8 processing boundary. The live MIDI runs therefore differ in timing.

## Scope

The current preset, BLE, display and storage models cover the changed paths. Two strict Legacy boots started with scene D stored and a custom MID1 map on channel 3. The old record with a zero padding word loaded A. The new record with Last Used loaded D. Both accepted CC48 and preserved the original bank and settings bytes. Sound Editor tests cover 0.7.2 over modeled BLE, 0.7.3 over modeled USB and 0.7.4 over both. The 0.7.3 → 0.7.4 OTA test passed for both profiles on synthetic NOR, including rejection of the wrong profile. The older M6 adaptive test stops on its initial KENTAUR install on both the unmodified baseline and this revision. This test precedes the current preset engine.

Physical power cycles, Central and Peripheral reconnects with real controllers, sustained DMA8 playback and listening checks remain open. The timing figures above are simulator results.
