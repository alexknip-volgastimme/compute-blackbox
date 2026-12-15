# SPL2 · optional CPU1 work in a synchronous LLFX

The paired 0.4.0-alpha.1 firmware adds SPL2. The public default remains 0.3.0. Use the [test installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.4.0-alpha.1) for either hardware profile.

## Choosing an execution path

| Path | CPU0 | CPU1 | Constraint |
|---|---|---|---|
| Synchronous | In-place DSP on the current slice | None | Fit the audio deadline |
| Async wet | Capture and mix, optional spillover | Wet processing in one of three banks | One wet owner, fixed audio return |
| [SPL1](../sdk/llfx/SPL1.md) | Immediate head and IR binding | Phased convolution tail | LIR1 selector, enable switch, float stereo return |
| [NAM Layer Split](../modules/nam/README.md) | Model prefix | Suffix for the next 8 frames | Exclusive CPU1, model-specific shared packet protocol |
| SPL2 | Immediate head in every mode | Optional phased analysis or synthesis | One phased owner, CPU0 must handle a missing reply |

SPL1 already solves immutable submission, phase dispatch, stream generations, playback deadlines and retirement. SPL2 reuses [that lane](../firmware/core/split_lane.h), the single mailbox, the wet dispatcher and the aligned first-fit allocator. It removes the required IR binding and fixed wet buffer for modules that exchange their own messages. CPU0 never waits for a reply. NAM also checks once for completion. At DMA16 and larger, adjacent eight-frame quanta leave only the next prefix to finish a suffix. The prefix now keeps at least 14 layers in those slices. DMA8 retains the adaptive boundary starting at 12.

## Authoring

Start with the [manifest](../tests/fixtures/spl2/module.json), [head](../tests/fixtures/spl2/head.c), [worker](../tests/fixtures/spl2/worker.c) and [SDK accessors](../sdk/llfx/split.h). Build with the standard SDK command.

```sh
python3 sdk/llfx/build.py tests/fixtures/spl2/module.json tests/fixtures/spl2/head.c build/host/spl2.llfx
make CC=clang spl2-test
```

Set `abi_minor` to 4. In `split`, declare `mode_control` as a zero-based control index. Its range starts at zero, step one, maximum 1–255. Zero selects CPU0 alone. Each nonzero value requests an independent stream. The fixture measures peaks in every mode, receives analysis in mode 1 and applies it in mode 2.

* Keep CPU0 detector history in the head state. Honor `ctx->reset` on a stream discontinuity. A worker mode change alone preserves that history. RAW INPUT and AUX AUDIO remain CPU0 borrows. MIDI I/O runs on the head. Copy scalar events, offsets and samples into the outgoing message. Never export borrowed pointers.
* `llfx_capture(ctx)` is null until a worker is attached. Otherwise its offset counts frames within the block. Initialize the message at offset zero, accumulate across slices and finish all writes before returning. The optional pre-head stereo PCM capture is independent of the message.
* CPU1 gets private history, a copied parameter port, immutable constants, optional PCM and `llfx_message(job)`. The host snapshots values at block completion and anchors native clock fields to the first slice. Run consecutive [begin, end) phases. Honor reset at phase zero, including after a dropped capture. Initialize and finish the full result through `llfx_reply(job)` before the last phase returns.
* `llfx_result(ctx)` points at the entire reply for the duration of a callback. For audio, index it with the capture offset. For descriptors or spectral state, agree on a bounded layout in a shared module header. Results for block j are available only in block j+D. Readiness is latched at its first slice. A null result applies to the whole block. Hold, fade or ignore missing analysis locally. The dry path incurs no extra buffering.

For SPEKTRALMASCHINE, a head can keep detecting attacks while the spectral engine is idle, send peak and event positions, then apply a returned spectrum or envelope to current audio. A future accelerated worker still has to finish its writes before publication. No accelerator, DUCK or MORPH algorithm is part of this change.

## Negotiation and storage

Query op 9, index 2 via USB or BLE before upload. Payload byte 0 is page revision 1. Bit 0 of byte 1 advertises SPL2. Missing or unknown pages mean unsupported. The [browser transport](../web/llfx.js) performs this check only for SPL2 transfers. Index 0 and the identity page are unchanged.

The native entry signatures and port sizes are unchanged, so ABI 1.4 remains sufficient. Header byte 35 selects execution profile 3. Older hosts reject that value. Container 1/2, LMD1 metadata, UI rules, snapshot width, stable bit coordinates and module version remain independent. Keep the module ID and existing controls, including MIDI assignments, when adding a mode. Reserve an unused coordinate or use the existing layout migration mechanism. Active worker state is transient and never enters a preset.

Use the 16-byte [SPL1 descriptor layout](../sdk/llfx/SPL1.md) with magic SPL2, the same state, constants, entry and phase fields, and these changes.

| Offset | Value |
|---|---|
| 12 | Low 7 bits are send length in 16-byte units. Bit 7 omits PCM capture |
| 13 | Mode control index |
| 15 | Reply length in 16-byte units, 1–255 |

B is 32, 64 or 128 frames, D is 2–8 blocks, phases are 1–8. Set `send_bytes` to 0–2032 and `result_bytes` to 16–4080, both multiples of 16. Set `capture_audio` false for control-only work. The foreground allocates one aligned lease of

```
align16(worker state) + 2 × (send bytes + optional 8B PCM bytes) + (D+1) × result bytes
```

Here 8B means eight bytes per stereo frame times the block length. The fixture uses 1,120 bytes, or 96 without PCM. No IR scratch or separate task queue is allocated. Two captures prevent writes into an in-flight job. D+1 banks separate the current reply from the next destination. Late results expire. A stalled worker pins its image, instance and lease until completion or confirmed CPU1 retirement, even after replacement.

## Admission and limits

The existing adaptive DMA policy, FIXED selection and protection thresholds remain in force. SPL2 heads share the phased path's provisional 35 µs estimate per 8/16-frame slice. Actual graph peaks drive protection. Size the fallback to fit the same DMA. The host excludes active phased workers from destructive measurement trials. One active SPL1 owns the lane even with Long off. NAM reserves the worker. REAMP suspends SPL2. Otherwise the first requesting compatible slot wins. Wet work can share when its block fits B. Every other SPL2 head continues on CPU0. A missing contiguous allocation, three consecutive missed returns or three late phases disable that mode until a mode change. The stored control remains intact. Inspect op 13 counters for misses, drops, overruns and active mode.

For the next UI stage distinguish requested mode, active worker and temporary fallback. Keep control identity independent of presentation and preserve hidden values when a group changes. The test module is excluded from the published library.

## Verification

Compared e4bb4a9 with firmware inputs 13bdec54cc4d, Legacy, COMPUMULATOR strict at 360 MHz, 48 kHz, default 12,000-frame impulse/pluck, one unchanged published module per run. CPU columns show CPU0 IRQ duty and CPU1 scheduled time, including dispatcher overhead. Each arrow runs from baseline to candidate.

| Module | DMA | CPU0 % | CPU1 % | IRQ peak µs | Impulse latency, frames |
|---|---:|---:|---:|---:|---:|
| KENTAUR | 8 | 11.00 → 11.15 | 1.92 → 1.92 | 37.67 → 42.73 | 16 |
| KENTAUR | 16 | 9.28 → 9.41 | 1.92 → 1.91 | 49.60 → 72.15 | 32 |
| DIGITAL DELAY TEMPO | 8 | 6.38 → 6.96 | 4.69 → 4.68 | 31.35 → 41.39 | 16 |
| DIGITAL DELAY TEMPO | 16 | 4.37 → 4.92 | 4.70 → 4.66 | 43.43 → 44.71 | 32 |
| NAM-DUAL | 8 | 48.86 → 49.12 | 50.71 → 50.59 | 100.04 → 99.37 | 30 |
| NAM-DUAL | 16 | 49.72 → 54.74 | 50.22 → 43.39 | 184.70 → 201.28 | 46 |
| SPL2 analysis | 8 | 6.63 | 2.03 | 33.73 | 16 |
| SPL2 analysis | 16 | 4.44 | 2.03 | 42.43 | 32 |

The six paired outputs matched byte for byte with unchanged latency. Each SPL2 run completed 375 worker phases. The [Modern scenario](COMPUMULATOR.md) also completed 375 phases per run with matching PCM, 16/32 frames of impulse latency and 6.63/4.44% CPU0 IRQ duty on DMA8/16. All candidate runs retained the active slot and selected DMA with zero late, masked or overwritten blocks and zero worker misses. Higher peaks and the NAM CPU0 increase at DMA16 warrant physical checks under contention. Application size grew from 240,796 to 242,476 bytes. Legacy and Modern have 33,812 and 25,620 bytes of slot headroom. Static SRAM section sizes and the parameter buffers are unchanged. These figures exclude runtime high-water measurements.

The host suite covers late work, retirement, two instances, mode changes, control-only allocation, offline CPU1, CAB with wet sharing and loader validation of the published catalog. Both profiles passed offline package and synthetic NOR update checks. Physical analog latency, sustained USB/BLE traffic, real CPU and SRAM peaks, and listening acceptance remain open.
