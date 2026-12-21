# COMPUTE 0.7.3 · LIVE and MIDI

[Release notes](../../../CHANGELOG.md) · [MIDI](../../MIDI-CONTROL.md) · [USB controller setup](../../CHOCOLATE.md)

## Panel

These are frames from the production renderer on the host LCD model. Each 240 × 240 RGB565 frame is scaled 2× with nearest-neighbour sampling. Run the chain screens fixture in `make m7-test` to recreate them.

| LIVE · SCENES | LIVE · PRESETS | Global Settings |
|---|---|---|
| ![LIVE with scene navigation](live.png) | ![LIVE with preset navigation](live-presets.png) | ![Live FSW immediately after Default Page](global-fsw.png) |

The host panel tests cover short presses in LIVE, preset selection with Auto Discard and both confirmation modes, returning to LIVE, and CC16, CC20 and CC21 while the switches control presets. The NOR model checks the separate editor fields, backup and restore, including the optional 40-module library.

### New empty preset from Sound Editor

The CHAIN header switches from centered digits to a left-aligned placeholder. The host test compares the incremental update with a cold redraw, pixel by pixel.

![CHAIN after creating an empty preset from the editor](editor-empty.png)

## Chocolate Editor

Chromium offline screenshots from `tests/chocolate_browser.py`. The test uses simulated Web MIDI for connection, backup, writes and full readback. The optional capture input to `tests/chocolate.mjs` uses published FootCtrl_031 response packets from [cbix](https://github.com/cbix/mvave-chocolate-sysex/tree/612e107). No physical device was connected for these checks.

| Model | Desktop | Mobile |
|---|---|---|
| Chocolate · Experimental | [Performance at 1280 px](chocolate-1280.png) | [Performance at 390 px](chocolate-390.png) |
| Chocolate Plus | [Scenes at 1280 px](plus-1280.png) | [Scenes at 390 px](plus-390.png) |

## Firmware footprint

[0.7.2 inputs](https://github.com/alexknip-volgastimme/compute-blackbox/commit/627bb981530e) are an ancestor of main at 55962f9. Rebuilding both old profiles reproduced the published package digests. The initial 0.7.3 build used 86c8d6fe264a. The display fix uses 0d103ed3526a. Both profiles keep the same LIB5 layout. No experimental DMA changes were included. DSP, LLFX ABI 1.4 and the audio IRQ path are unchanged.

| Static measurement, bytes | 0.7.2 | 0.7.3 |
|---|---:|---:|
| Application | 267536 | 267776 |
| Legacy free in application slot | 8752 | 8512 |
| Modern free in application slot | 560 | 320 |

The additional 240 bytes exceed the default zero-growth comparison threshold. Both images fit, with little room left on Modern. See the [package digests](../../../web/firmware/0.7.3/manifest.json) and [Basic Pack files](../../../web/basic/manifest.json).

Physical acceptance still includes power cycling, pedal display and long-press combinations, switching presets during live audio, and USB MIDI on each controller revision. Verify press and release events, expression range, TRS, SysEx, backup restoration and Plus group switching with the actual hardware.
