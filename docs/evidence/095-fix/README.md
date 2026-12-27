# COMPUTE 0.9.5-fix

[Recommended 0.9.4](https://alexknip-volgastimme.github.io/compute-blackbox/) · [Testing 0.9.5-fix](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.9.5-fix) · [Manifest](../../../web/firmware/0.9.5-fix/manifest.json)

## What the replay establishes

The released inputs `e15353f4ad16` are the merge base with `5f28e779b9f4`. Rebuilding both native pairs reproduced all four FWSC digests. The 0.9.5 release branch incorporated main at `d1395efe` and `c84f9f64`. The application changes were LLFX cost reuse (`ee4b38d7`), MIDI chord publication (`beead6fe`, `c949de5d`) and XIP placement of timer reads (`5f28e779`). All are retained. The graph history bug already exists in 0.9.4.

On clean boots both releases admitted HARD GATE at DMA8. With a matching graph record vetoing all five sizes, REMOVE followed by ADD returned status 6 and the exact string `No compatible DMA` on both. The first rejection is in `plan_graph_for`. After resource filtering, `faults | budget` removes each mode from the ordinary selection. Preset recall via DMA_EDIT still offers these modes for measurement. DMA_TOPOLOGY previously left the probe mask empty. No timing trial ran.

The 12 records occupy 2112 bytes in NOLOAD SRAM. A marker in the last record survived boot on both old builds. A second replay copies the entire 176-byte vetoed record into the last SRAM entry before booting the same build with an empty chain. Its first ADD fails on both old builds without any runtime injection. The fix clears that entry and starts at DMA8 without a probe. The table addresses differ between releases (0x01c623d8 and 0x01c61e38), and the planner checks a complete graph key. A dirty byte alone does not establish a matching stale record. There is no trace of the first failure on the reported pedal.

## Fix and safeguards

* Clear the linker-bounded .fx_states range before either audio worker, USB or preset restore. This includes instance descriptors, split and wet banks and MIDI state. Keep crash breadcrumbs and the LIB6 NOR log separate.
* Preserve normal starts. Only a fully vetoed explicit topology edit or a manual activation from all bypassed may reoffer structurally legal sizes to the muted trial. Keep the one-second backoff, stream and worker checks. Start at the lowest permitted size. Clear its veto only after timing and bank startup both pass. Scene and CC operations retain their existing policy.
* Keep the current instance during a possible REPLACE retest. The preliminary screen checks images, active slots, routing type, services and clock. It can conservatively require simultaneous storage when controls or tails differ. The exact planner still checks the full key. Ordinary replacements retain the existing contiguous allocation path.
* The FIFO stores 60 cold estimates for 8 and 16 frames. Identity includes the image CRC, module ID and implementation version, starting controls, BPM, clock and a device/build scope. A hit supplies no state, admission or fault history. Pitch, NAM and worker paths retain their dedicated estimates. DIGITAL DELAY v10 is synchronous. The separate DIGITAL-DELAY-TEMPO v7 fixture exercises its archived Async Wet implementation.
* Generate the same profiling input two stereo frames at a time outside the timer. This restored USB OUT admission on a cold six-effect boot with ABI 1.4 images. Frame counts, timing windows and DSP thresholds remain unchanged.

For a refusal, capture **DMA Diagnostics → Recent DMA decisions** before the eight-event ring wraps. Save the operation, graph fingerprint, prior/actual size, active services, eligible and vetoed sizes, measured rows, peaks and rollback status. The measured-size count describes distinct sizes. COMPUMULATOR also exposes the cumulative `dma_admission.attempts` counter. An empty trial set on a busy stream differs from a measured deadline failure.

## Emulator results and outstanding checks

The strict comparison used the two native pairs and build `d3de6d7ed4eb` at 360 and 396 MHz. All 48 matched module, clock and hardware combinations selected DMA8 in each version. The 12,000-frame output captures after warmup were bit-identical across versions. There were no late blocks, overwrites or wet misses in these captures.

| Firmware | Mean CPU0 IRQ | Mean CPU1 scheduled | Minimum slack |
| --- | ---: | ---: | ---: |
| 0.9.4 | 13.070% | 8.161% | 65.46 µs |
| 0.9.5 | 13.157% | 8.153% | 84.29 µs |
| 0.9.5-fix | 13.178% | 8.153% | 78.07 µs |

The separate FIXED16 system comparison against 0.9.5 fails the default zero-growth checks. CPU0 IRQ duty rises by 0.0121 percentage points on Legacy and 0.0104 on Modern. Peak IRQ rises from 8.77 to 11.27 µs. A Legacy control with XIP miss cost removed from the model shows equal 6.27 µs peaks. The application adds 992 bytes of code, leaving 37,356 bytes of Flash headroom. SRAM reservations and the 32-frame impulse latency are unchanged. No check thresholds were changed. Measure real cache and interrupt timing on the bench before considering promotion.

Under a complete history veto a successful DMA8 trial took 18,144 frames (378 ms) including warmup. The simulated amplifier stayed muted for 431–433 ms including transitions. A deliberately overloaded replacement failed, the immediate retry performed no new trial, and a later retry measured again. Late and overwritten blocks in that test occurred only while muted. The previous chain resumed and accepted a subsequent light effect.

## Reproduction

Use the matching ELF and text.bin beside each FWSC. Run the new COMPUMULATOR frontend against the original images with `--baseline`. Substitute the Modern image and repeat at 396 MHz. Each run needs a fresh output directory.

```sh
sh tools/build.sh m12-pair
python3 tools/stage_firmware.py --check
python3 tests/dma_history_compumulator.py build/m12-unified/*.fwsc build/history-360 --empty --cycles 100
python3 tests/dma_history_compumulator.py build/m12-modern/*.fwsc build/history-396 --mhz 396 --stress
make -f Makefile -f docs/evidence/095-dma/cache.mk dma-cache-test
python3 tools/agent_checks.py installer
node tests/lib6_roundtrip_guest.mjs "$(PYTHONPATH=tools/compumulator python3 -c 'import build; print(build.binary())')" Legacy
node tests/lib6_roundtrip_guest.mjs "$(PYTHONPATH=tools/compumulator python3 -c 'import build; print(build.binary(True))')" Modern
```

The guest update tests use the fixtures from `tests/lib6_transition.mjs` in the installer suite. They run the application and RAM updaters on the same populated NOR in both directions. The ROM handoff is simulated.

Use the [bench procedure](../../BENCH.md) for pedal acceptance. Retain the first failed decision before another edit or reset, measure the analog mute interval and verify both directions of the ordinary 0.9.4 update on an occupied device. No Clean Install is required.
