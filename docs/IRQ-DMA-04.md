# Unified 04 · CPU0 publication and MINIMAL recovery

BlackBox_974, LIB4. Base 3ac16e4, Unified 03. The Modern build is unchanged.
The two firmware changes are [publication](https://github.com/alexknip-volgastimme/compute-blackbox/commit/c47671b) and [admission and recovery](https://github.com/alexknip-volgastimme/compute-blackbox/commit/892bb6d).

## What changed

- [commit_latency](../firmware/core/adaptive_dma.h) prepares timing entries, slot changes, tail plans, worker and MIDI metadata before disabling CPU0 interrupts. Publication still validates services, merges live tail state and switches the route atomically. No change to IRQ routing, worker ownership or LLFX code.
- A CC followed by re-enable could leave the timing key behind actual rendering. Isolated costs then triggered muted qualification during playback. Queued controls changed the key and started more sweeps. A warm, dry, resident graph can now use its measured peak and the cost of returning slots for a guarded trial at the current small DMA. Existing measurements of the target and fault vetoes take precedence. No new qualification is inferred.
- [Admission](../firmware/core/dma_admission.h) records failed sizes separately from transient pressure. A failed sweep cannot be retriggered by identical toggles. A promotion remembers the pre-probe DMA and reuses recovery hysteresis. An actual measured rejection blocks automatic descent at that key. A new workload can be evaluated normally.

## Targeted evidence

COMPUMULATOR strict, 59842cab93571ad73a763165e5e730c0c946f928, 48 kHz. Same DI and control scenarios as the IRQ audit. CPU0 masking and IRQ entry were traced passively in the model. Values are observed maxima and minima. CPU0 duty measures time in ALNK. Board interrupt timing, analog latency and listening remain open.

S+3 is POLY24 → ORGANOID → NEBELMASCHINE → KENTAUR ×3, limit 90. The first 600 ms contain 24 bypass changes, 24 DENSITY changes and two scene changes. Fixed DMA8 is 166.67 µs per block.

| Fixed DMA8, 600 ms | Unified 03 | Unified 04 |
|---|---:|---:|
| 360 MHz, original phase, longest commit mask / IRQ entry, µs | 41.69 / 34.54 | 26.81 / 22.66 |
| 360 MHz, original phase, min slack / CPU0 duty | −8.74 µs / 80.85% | +6.39 µs / 80.96% |
| 360 MHz, five phases combined, late / TX reclaimed | 19 / 16 | 0 / 0 |
| 360 MHz, five phases, max entry / min slack, µs | 38.65 / −15.14 | 25.29 / +0.45 |
| 396 MHz, original phase, longest commit mask / IRQ entry, µs | 40.52 / 33.14 | 26.64 / 26.39 |
| 396 MHz, original phase, min slack / CPU0 duty | +14.68 µs / 73.37% | +13.87 µs / 73.52% |

Two shifted MIDI checks still saw the preceding mask 500 frames after CC. Additional reads found the intended masks by 850 and 650 frames respectively, before the next toggle at 1024. The stable three-effect render was byte-identical. All eight editor write/read pairs succeeded.

| MINIMAL S+3, 12 s | Probes | Final DMA | Longest stereo zero run | Late / reclaimed / fault count |
|---|---:|---:|---:|---:|
| 03 at 360 | 3 | 128 | 3643.15 ms | 3 / 3 / 9 |
| 04 at 360 | 0 | 8 | 0.52 ms | 32 / 19 / 56 |
| 03 at 396 | 3 | 128 | 2771.54 ms | 1 / 1 / 3 |
| 04 at 396 | 0 | 8 | 0.52 ms | 0 / 0 / 0 |

All ended with six slots enabled. The old runs include muted trials at multiple sizes. Their misses occurred while muted. The new runs stayed live at DMA8 with zero DMA gaps. Fault counters can count multiple symptoms of one late block. At 396 MHz peak IRQ was 157.74 µs, minimum slack +8.92 µs and CPU0 duty 77.70%.

**Open DSP budget at 360 MHz.** All 32 misses occurred after the controls stopped, first at frame 42776. In 27 the IRQ duration alone exceeded the block period. Peak IRQ was 177.86 µs, minimum slack −11.28 µs and CPU0 duty 85.43%. For context the 03 fixed DMA8 audit had 49 misses, 29 reclaimed and 85.39% duty. The largest retained individual slot measurements at the end of 04 were POLY24 69.92 µs, ORGANOID 47.92 µs, NEBELMASCHINE 17.25 µs and KENTAUR 10.75 µs each. These independent peaks need not coincide. The evidence establishes a chain overrun and does not isolate a single faulty LLFX. No DSP changes.

- USB duplex control at 360 MHz passed with 600/600 packets, zero lost packets, zero underruns and 104 impulse frames on both builds. CPU0 IRQ / CPU1 outside dispatcher went from 47.34 / 38.09% to 47.68 / 38.10%.
- [Transient pressure](../tests/dma_recovery_live.py) passed 8 → 16 → 8 with pending cleared. Deliberate overload still caused a 36.40 ms zero run (03 had 35.06 ms). The [smaller-fault fixture](../tests/dma_admission_compumulator.py) forced a cold admission, correctly stayed at 16 after one muted sweep and did not remute after settling. Cold qualification of an unknown graph can still interrupt sound. [Host tests](../tests/wet.c) cover cached 128 recovery and failed sweep suppression.
- Application code grew by 1120 bytes. Static SRAM reservations, loader and OTA binary are unchanged. No pedal was connected.

## Pedal acceptance

On a free BlackBox_974 record a continuous DI loop and output at both clocks. Reset counters between passes. Repeat the S+3 bypass, parameter and scene sequence on fixed DMA8 and MINIMAL with the editor active. Continue for at least 30 s. Check that the enabled mask follows the commands, sound returns, a transient load can subside without repeated mute, and no unexplained 128 persists. Compare IRQ entry and TX timing to the hardware DMA edge separately from DSP execution. Log late, reclaimed and fault deltas separately. Repeat with USB duplex and a stable three-effect reference. Treat any dropout or fault as a failed operating point.
