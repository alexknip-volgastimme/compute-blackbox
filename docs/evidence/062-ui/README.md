# COMPUTE 0.6.2-ui · pedal and editor review

[Controls](../../LLP.md) · [Legacy and Modern packages](../../../web/firmware/0.6.2-ui/manifest.json) · [Measurements](measurements.csv) · [Strict scenarios](scenarios.json)

Serve this branch with `python3 -m http.server 8000 --bind 127.0.0.1 --directory web`. Open [Demo](http://127.0.0.1:8000/demo.html), [Editor](http://127.0.0.1:8000/editor.html) or the [installer](http://127.0.0.1:8000/). The installer defaults to **0.5.2-dma3**. The second choice is **0.6.2-ui**. Back up the pedal before switching firmware. Keep the original backup for downgrade.

## Pedal

The host panel model runs the firmware renderer. `make m7-test` writes 240 × 240 RGB565 frames to `build/host/ui-*.rgb565`. These PNGs keep the original pixel dimensions. DRV is the Drive category.

| CHAIN | Serial | LIVE |
|---|---|---|
| ![Preset title](pedal/ui-chain.png) | ![Selected effect](pedal/ui-serial.png) | ![Scene A](pedal/ui-live.png) |
| **Presets** | **Save As** | **Save copy** |
| ![Save selected](pedal/ui-presets.png) | ![Address](pedal/ui-save-as.png) | ![Optional edits](pedal/ui-save-copy.png) |
| **Replace FX** | **Parallel 1 + 1** | **Parallel 2 + 2** |
| ![Cancel selected](pedal/ui-replace.png) | ![Two branches](pedal/ui-parallel.png) | ![Four effects](pedal/ui-pairs.png) |
| **SPLIT** | **MERGE** | **Balance** |
| ![Split selected](pedal/ui-split.png) | ![Merge selected](pedal/ui-merge.png) | ![A 62 percent and B 38 percent](pedal/ui-balance.png) |

## Editor

Chromium with the Demo pedal. Use **+ ADD FX → Before slot 1 → SPLIT** to start at FET COMP. Add KENTAUR in B. Move MERGE one place right. KENTAUR stays selected as its slot changes from 2 to 3. Select MERGE to adjust Balance.

| Serial | Dry branch |
|---|---|
| ![Serial](editor/serial.png) | ![Dry](editor/dry.png) |
| **Two effects on each side** | **Effects before and after** |
| ![Two by two](editor/pairs.png) | ![PRE and POST](editor/pre-post.png) |
| **Dragging Balance** | **768 px** |
| ![Balance](editor/balance.png) | ![Tablet](editor/tablet.png) |

| 390 px | MERGE on mobile |
|---|---|
| ![Mobile chain](editor/mobile.png) | ![Mobile Balance](editor/mobile-balance.png) |

## Dynamic latency · build 0fd745ea97ca

Install the refreshed 0.6.2-ui build, then use **Library → PLATFORM → Details → Reinstall** for an existing v1. Both version strings stay the same. The firmware uses the [optional r0 return](../../../sdk/llfx/README.md#dynamic-latency-on-synchronous-abi-14) after the module switches its active signal path. Instance size and SRAM reservations are unchanged. The firmware uses another 288 bytes of Flash. PLATFORM occupies 4,028 bytes with 192 bytes of state.

[Paired strict DMA8 measurements](platform-dma8.csv) compare the original 0.6.2-ui and PLATFORM v1 with their refreshed builds, using the built-in 12,000-frame probe at 360 MHz. Both profiles match PCM exactly for each mode. CPU0 IRQ duty and peak time decreased in all six pairs. Total impulse latency stays at 16 frames for native and JAZZ, 21 for 2×. Run `make platform-test` and `python3 tests/dynamic_latency.py <fwsc> <new-output-directory>` for the return contract, live MIDI edits, duplicates, older binaries and NAM alignment. Physical listening and timing remain open.

## Original UI build verification

The 0.5.2-dma3 source at 93d282acc634 and main diverged at c5ab651593bf. Main already includes the DMA3 core fixes and raw-input DUCK. No firmware changes intervened between 0.6.1-parallel (37a528857354) and 0c3177d. These measurements used 3e770e183227. The app shrank by 304 bytes and BSS by 16 bytes. Flash headroom is 13,044 bytes on Legacy and 4,852 on Modern.

- The panel, preset and route models, browser tests with simulated USB and BLE, package checks and Flash model upgrades and downgrades passed. The release checks flagged a timing increase on the empty DMA16 route. CPU0 IRQ went from 1.921% to 1.942%, CPU1 scheduled from 1.902% to 1.936%, peak IRQ from 11.40 to 36.39 µs. The Mass Distortion output-volume assertion also fails on the unmodified base.
- COMPUMULATOR strict at 360 MHz compared 23 cases per profile with 0.6.1-parallel. FIXED8 and MINIMAL held DMA8. One additional USB routing case per profile ran at DMA16. All 46 pairs matched latency. No new DMA faults, late blocks or overwrites during capture. Both builds recorded three faults before capture on the stereo UNI-VIBE → NAM A2-Lite → short CAB chain. In its synchronized Modern FIXED8 run the minimum slack fell from 53.50 to 41.14 µs.
- PCM matched bit for bit in 39/46 comparisons, including all static Parallel routes. Four scene transitions differed for 136 frames and two MINIMAL Balance edits for 84 frames, then matched. Both builds masked 30 completions over two preset recalls. Modern FIXED8 UNI-VIBE started eight frames apart with timed warm-up. With exactly 51,200 warm-up frames both profiles matched in both modes. Keep these timing and listening checks open.

To replay a case, save one value of [scenarios.json](scenarios.json) as `case.json` in this directory. Use a matching build with its ELF alongside the package.

```sh
tools/compumulator.sh run --mode strict \
  --firmware build/m12-modern/COMPUTE-0.6.2-ui-Modern-BlackBox.fwsc \
  --scenario docs/evidence/062-ui/case.json --out build/check-ui
```

## On the physical pedal

- [ ] Back up both profiles. Verify in-place upgrade, startup, contrast, LEDs, encoder direction, HOME timing, LIVE, tuner and footswitches.
- [ ] Check the six buttons at 700 and 1,400 ms, MOD chords, MIDI Learn, TAP, sequencers and hold functions. Listen for bypass during Replace.
- [ ] Exercise the three discard policies, SAVE, SAVE AS, power cycle, scene restore, MIDI PC/CC and old 15/16-effect presets with missing modules.
- [ ] Move both junctions and duplicate effects. Sweep Balance over real USB and BLE during audio, change presets mid-drag and check the last value.
- [ ] Listen for clicks at scene and Balance transitions. Measure cold-start faults, DMA8, latency and IRQ slack with the stereo chain under active LCD and MIDI load. Verify downgrade with the saved backup.
