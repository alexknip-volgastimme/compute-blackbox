# COMPUTE 0.4.6 · LLFX UI polish

[Installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.4.6) · [Paired manifest and SHA-256](../../../web/firmware/0.4.6/manifest.json) · [SDK](../../../sdk/llfx/CONTROLS.md#ui-2-in-compute-046)

Firmware build `06c6021c4210` includes the Restore Stock work from `62bc78c`. Install the firmware before updating the affected modules. The editor checks capability 0x08 on op 9 page 2 before transfer.

## Scope

Reviewed all 41 COMPUTE layouts. The 14 packages below have new presentation metadata. Their executable payloads and parameter descriptors match 0.4.5 byte for byte. The remaining 27 COMPUTE and 70 LEGACY packages are unchanged. Basic Pack retains the same 30 IDs in order.

| Change | Modules |
| --- | --- |
| Inline EQ or TRACKING | RITMIK AMP, POLYHARM |
| Inline OUTPUT | FLANGER, PHASER, QUADRAMASCHINE, ORGANOID, SCHWARZLOCH |
| Inline OUTPUT and pedal settings in SETUP | PITSCHMASCHINE, GLITSCHMASCHINE |
| Hold, latch or foot settings in SETUP | STRECKWERK, MIDIMASCHINE, ROTORMASCHINE, NEBELMASCHINE, SPEKTRALMASCHINE |

UI 2 reuses a group flag and field group 62. DSP ABI remains 1.4. Menus and inline fields share visibility and navigation. The editor keeps both kinds open. GLISS stays in PITCH. The original effect-specific sync, tails and trigger behavior remains in place.

## Pedal model · 240 × 240

| RITMIK AMP | STRECKWERK SETUP | SETUP continued |
| --- | --- | --- |
| ![Inline EQ](ritmik-eq.png) | ![First page](setup1.png) | ![Second page](setup2.png) |

Turn PARA to select a step. Press to toggle value editing. Hold and turn to change the length immediately, then release to resume the previous mode. HOME exits.

![Selecting a step](sequence.png) ![Changing length](seq-held.png)

## Chromium

![GLITSCHMASCHINE chain](glitschmaschine-chain.png)

![PITSCHMASCHINE desktop](pitschmaschine-desktop.png)

[Full mobile view at 390 px](pitschmaschine-scroll.png) · [RITMIK AMP desktop](ritmik-amp-desktop.png)

## Resource comparison

All sizes in bytes. Static SRAM sums RAM code, pool, effect states, BLE, data, BSS and noinit. Stack high water was not measured.

| Profile | App 0.4.5 | App 0.4.6 | Slot free | Static SRAM 0.4.5 | Static SRAM 0.4.6 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Legacy | 245756 | 245452 | 30836 | 403464 | 403480 |
| Modern | 245756 | 245452 | 22644 | 403464 | 403480 |

## Targeted checks

- The panel model exercised 14 updated modules and CHORUS ENSEMBLE, including incremental versus cold draws, inline and menu navigation, replacing an open EQ, conditional fields, multi-page SETUP, scene position, tails persistence and sync.
- The host exercised fixed sequences and 2, 8, 9, 16, 17, 24 and 32 steps, cursor clamping, release in both modes, preserved values, HOME and other exits. PITSCHMASCHINE DSP, micro presets, trigger ownership and preset round trips passed.
- Chromium exercised USB and BLE clients against modeled devices. Checked 16, 8 and 4 columns, 84 px sliders, chain label widths at 350, 390, 820 and 1280 px, inactive steps, remote edits, discard and stale revisions.
- Checked both firmware packages, 0.4.5 update paths, rejection of incompatible images, catalog checksums, Basic Pack and installer selection. No full DSP audit.

The owner performs hardware acceptance. Physical encoder timing, LCD behavior, radio performance and sound remain to be confirmed on the pedal.
