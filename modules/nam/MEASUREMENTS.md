# NAM DUAL v2 → v3

## Measurement boundary

The baseline is the v2 LLFX rebuilt from `776b71aff359c4a3cbc503f2a8c5800dc06bd665`. It matches that commit's library SHA-256. Both engines ran on the same freshly built M12 Legacy firmware (0.5.0-alpha-fft3), [COMPUMULATOR strict](../../docs/COMPUMULATOR.md), pinned FM-1 emulator `59842cab93571ad73a763165e5e730c0c946f928`. All times below are simulated. No firmware, clock policy, ABI or worker changes are needed.

The table covers the reference capture, 48 kHz mono 24-bit DI, 6,144 frames after 1,500 ms warmup, stock 360 MHz. The DI and four additional user captures are private. The repeatable tests below use the repository fixtures. The minima apply only to these workloads.

| Per capture | DMA8 v2 | DMA8 v3 | DMA16 v2 | DMA16 v3 |
|---|---:|---:|---:|---:|
| Actual DMA | 8 | 8 | 16 | 16 |
| CPU0 IRQ mean / peak, % | 48.90 / 53.14 | 45.20 / 50.27 | 54.53 / 56.48 | 50.17 / 52.46 |
| CPU1 active mean / max sampled suffix, % | 48.74 / 49.40 | 43.80 / 44.80 | 41.60 / 42.55 | 37.34 / 38.15 |
| CPU0 IRQ + CPU1 active, % of one core | 97.64 | 89.00 | 96.12 | 87.51 |
| LLFX only, sampled cycles per 8 frames | 55,644 | 50,472 | 55,634 | 50,457 |
| Peak IRQ, µs | 88.56 | 83.78 | 188.25 | 174.87 |
| Minimum IRQ slack, µs | 78.10 | 82.87 | 145.08 | 158.46 |
| Sampled stack CPU0 IRQ / CPU1 user, bytes | 1236 / 428 | 1192 / 400 | 1236 / 428 | 1220 / 400 |
| Extra delay, samples | 8 | 8 | 8 | 8 |
| Late / overwritten / NAM misses / new DMA or CPU1 faults | 0 | 0 | 0 | 0 |
| Paired 24-bit PCM | reference | identical | reference | identical |

CPU0 includes the entire IRQ. CPU1 mean uses sampled time outside the dispatcher. Its peak column is the highest **last completed suffix** seen in snapshots every 8 frames, divided by 4,000 timer ticks. It does not bound the whole core or all individual suffixes. Mean prefix / suffix ticks at DMA8 were 1766 / 1934 → 1618 / 1737. At DMA16 they were 2051 / 1648 → 1866 / 1477. The DMA8 boot counters already contained 3 / 2 DMA6 faults before capture. The counters did not increase during playback. Pre-activation empty-preset tests started clean.

### Where the cycles went

The factory executable begins 7,520 bytes into the LLFX payload. Group PC histogram ticks by object symbol offset, divide by ticks per CPU cycle (8 here) and by 768 quanta. These are sampled estimates. Per-layer figures divide by the number of calls of that shape.

| DMA8, both cores | v2 cycles / quantum | v3 cycles / quantum | v3 cycles / call |
|---|---:|---:|---:|
| 21 six-tap layers, pxn_rdm6_asm | 28,755 | 26,571 | 1,265 |
| 2 fifteen-tap layers, pxn_rdm15_asm | 5,780 | 5,313 | 2,657 |
| Head, pxn_rdl16_asm | 1,397 | 1,143 | 1,143 |
| 22 activation / residual / skip passes, pxn_post5_asm | 11,295 | 10,940 | 497 |
| Remaining LLFX including addressing, packet, gains and output | 8,417 | 6,505 | — |

The activation pass keeps its weight base in a register instead of copying twelve words to the stack. The dot kernels process two groups of four contiguous samples, advance once and omit the final pointer writeback. The head has one output. At reset, six-tap layers with dilation ≥8 can skip five provably zero taps. The first prefix takes this shortcut only when the host resets the pipeline. A model change while running must still leave time for the previous suffix. The suffix uses its packet's age.

The handoff still transfers a 96-byte boundary activation in shared SRAM. The host checks completion, copies 64 bytes of return PCM, publishes seven control bytes and submits one job. There is no polling loop. Sampled worker_submit and nam_worker outside the LLFX account for about 82 and 53 cycles per DMA8 quantum in v3. Inlined barriers, copying and other host IRQ work are included in the route measurement. CPU0 IRQ work outside the LLFX averages about 2,876 cycles at DMA8, including unrelated processing. Dispatcher idle time is excluded. No physical SRAM contention measurement is inferred from these samples. The LLFX image, weights, stack and history run in SRAM. Both runs use the same image address, firmware XIP model and core clocks.

### Memory and bank packing

| Bytes | v2 | v3 |
|---|---:|---:|
| History | 88,704 | 83,808 |
| Total instance state | 89,452 | 84,556 |
| PI32 code | 9,318 | 9,190 |
| Factory LLFX | 17,082 | 16,954 |
| Seven-capture LLFX | 62,090 | 61,962 |

Each ring reserves `round_up((k−1) × dilation + 8, 8)` frames for an aligned write. The sum is 6,624. Each of 24 rings has eight leading zero frames and seven wrap frames. A delayed eight-frame read can cross the end by at most seven. Refresh the mirror only when the writer returns to zero. At model reset, negative positions use the zero prefix and can cross into the new history without reading stale frames. No reset-time bulk clear is needed.

Editor already flattens the architecture, stores dilation geometry, packs Q24 rows in MAC order and quantizes each model once. The existing 7,488-byte stride and 32-byte geometry survive unchanged. Runtime addresses depend on the ring cursor, reset age and active split. A second weight layout or bank of precomputed tap addresses would consume more storage and complicate existing IDs. No precision reduction or additional persistent scratch was used.

## Rejected alternatives

**Single core.** A laboratory wrapper ran both optimized stages sequentially on CPU0 in eight-frame units with zero pipeline delay. At DMA8 it used 88.45% mean IRQ, peaked at 151.34 µs and left 15.31 µs. With short CAB it peaked at 182.50 µs and incurred late and overwritten blocks. DMA16 alone left 39.12 µs. The wrapper was discarded. The production split settled at 12 alone, 11 with Chorus, 10 with short CAB and 9 with COMPUTRESSOR and CAB in MINIMAL. DMA16 held 14. The host still checks mailbox ownership, pins retiring jobs and fails safely. See [CPU1 lane](../../firmware/core/nam_lane.h).

**Vector Core.** [The grouped probe](../../tests/nam_vector.rs) exercises the pinned emulator's actual vector model. It reuses three descriptors for eight frames and three interleaved output channels, or one for the head. X strides over gathered Q20 rows, Y reuses the factory Q24 coefficients and Z advances by output width. The documented `Y ≥ Z > X` width restriction excludes the optimistic 32 × 32 → 32 case. A raw full-width accumulator result with the required truncation is unconfirmed on silicon. The emulator wraps a signed 64-bit dot accumulator and rounds half away from zero before saturation. PI32 shifts arithmetically. Over 64 deterministic inputs per layer, 18,122 of 35,840 dot results differed by one unit. Separate signed overflow and half-step cases check saturation and rounding.

| Eight frames | PI32 v3 sampled cycles | Optimistic vector busy cycles |
|---|---:|---:|
| Six taps | 1,265 | 1,674 |
| Fifteen taps | 2,657 | 3,810 |
| Head | 1,143 | 1,350 |
| All convolutions | ≈33,027 | 44,124 |

Even this lower bound omits gathering up to 1,600 bytes per layer, descriptor setup, submission, conversion, fences, result handling and shared FFT arbitration. The dependent next layer cannot consume an unfinished residual. Post-processing covers only a fraction of that time. Overlap cannot fix the arithmetic mismatch. No vector path, accelerator claim, new IRQ wait or FFT inside NAM was shipped. See [Hardware DSP](../../docs/HARDWARE-DSP.md).

**Upstream scope.** Checked OpenPocket `995c84b5`, FM-1 emulator `59842cab`, FM-1 dock `eaf0a515` and base `72e48cbb`. The available material did not establish a faster exact grouped operation. EttoreBox's public site `4be912f0` still describes compatible Lite imports. Current private firmware could not be inspected. Existing source attributions remain in [NOTICE](../../NOTICE.md).

## Regression details

* NAMCore reference ESR was −92.23 dB for both versions. Codec alignment at DMA8 is 24 samples including two DMA periods. Starting from bypass with a nonzero repeating block, 5,600 aligned frames matched exactly at each of DMA8 and DMA16, including the first response. The four additional captures matched individually at both sizes.
* Seven models at DMA8 matched for 96,000 frames. A short 6,144-frame window gave 82.99 → 82.88 µs minimum slack. The longer comparison gave 73.90 → 78.44 µs. Factory v3 sustained 480,000 frames, 60,000 jobs, 78.42 µs minimum slack and no missed, late, overwritten or masked blocks. Testing a simultaneous wrap of every ring requires a longer run.
* Fixed DMA32/64/128, MINIMAL (actual 8) and 396 MHz DMA8/16 produced identical factory PCM across versions. One additional Modern run at 396 MHz DMA32 was clean. Other measurements used Legacy.
* Short CAB and COMPUTRESSOR + NAM + short CAB in MINIMAL ran at 8, with slack 63.29 → 67.46 and 59.06 → 60.10 µs. Fixed 16 passed both. Fixed 8 admitted short CAB with v3 where v2 declined. The compressor chain still declined fixed 8. CHORUS ENSEMBLE at 8 gave 74.33 → 79.02 µs. Matching pre-DI running time matters for stateful neighbors. Where boot had run one or two extra jobs, the shorter warmup received 8 or 16 additional silent frames before DI. After removing that padding the five paired active chains matched exactly.
* Cold ACTIVATE from an empty MINIMAL preset succeeded over USB MIDI for the factory, four single captures and a seven-model bank. Factory minimum slack improved 43.21 → 64.37 µs. The old generic “NAM needs CPU1” refusal did not reproduce. NOR transfer still masks DMA completions while the old route is parked (26 → 25 factory, 94 → 94 seven models). A live reorder, remove, explicit Editor recall and scene switch passed with 136 masked completions during the recall, no gaps reported by the DMA frame counter and no new faults. This does not certify click-free transitions on a pedal.
* A 24,576-frame USB MIDI stress sequence included 170 gain messages, 23 model changes and four scene changes. Minimum slack improved 54.14 → 76.54 µs. No misses or new faults. Asynchronous changes reached different audio blocks (2,708 → 2,712 active quanta), so only stability is compared here.
* DIGITAL DELAY, room, SPEKTRALMASCHINE, Long CAB and a second active NAM could not start the conflicting graph. Requested USB Audio playback and capture delivered no streams while NAM continued. The strict negative probe reports this as missing USB audio. Host tests separately check both reservation directions, mailbox failure, retirement and balance. BLE transfer used the browser MTU-23 mock and host tests. Physical radio load, analog audio, SRAM timing and the original field refusal need the [pedal check](README.md#black-box-check).

## Reproduction

Use the v3 source snapshot at commit `b7ed47a` for the commands in this section.

Use the repository toolchain, Node 22+, Python and Rust. Keep old images outside the active library.

```sh
mkdir -p build/nam-proof/v1 build/nam-proof/v2
file=web/modules/pedal-effects-v1/NAM-DUAL.llfx
git show "bcee25c:$file" > build/nam-proof/v1/NAM-DUAL.llfx
git show "776b71a:$file" > build/nam-proof/v2/NAM-DUAL.llfx
make -B nam
sha256sum "$file"
sh tools/build.sh m12-unified
python3 tests/nam.py build/m12-unified/*fwsc
python3 tests/nam_ab.py build/m12-unified/*fwsc build/nam-proof/v2/NAM-DUAL.llfx "$file"
node tests/nam_upgrade.mjs build/nam-proof/v1/NAM-DUAL.llfx build/nam-proof/v2/NAM-DUAL.llfx
python3 tests/wireless_library_browser.py
cp tests/nam_vector.rs build/nam-proof/
cp "$(find build/compumulator -path '*/crates/fm1-soc/src/hwdsp.rs' | head -1)" build/nam-proof/
rustc -O --edition 2021 build/nam-proof/nam_vector.rs -o build/nam-proof/vector
build/nam-proof/vector "$file"
node tools/llfx-distribution.mjs
node tests/agent_llfx.mjs
```

Factory SHA-256 v2 `9339e2aa7544251787615cb1101b727a7302acbabacfbce7060d490b6a950fd8`

Factory SHA-256 v3 `5e42cbbca880171369bac373e89979162809aaf66ac16d879e3341d1515c6f29`

## NAM v5 and Smart Gate, COMPUTE 0.5.0-fft7

COMPUMULATOR strict, Legacy, 48 kHz, MINIMAL, AUTO clock, factory NAM at unity, repeated NAM input fixture. The panel test opens Smart Gate and toggles it on and off 20 times. CAB Short uses Atlanta. CPU0 is IRQ duty and CPU1 is scheduled time. Fault counts are changes during capture, excluding two pre-existing startup counts.

| Build and chain | MHz | DMA | CPU0 | CPU1 | Peak IRQ µs | Min slack µs | New DMA faults | NAM misses |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| a843e6180a61, v4 | 360 | 8 | 46.31% | 45.86% | 109.11 | −12.76 | 3 | 0 |
| 86c16f7317f0, v5 | 360 | 8 | 45.04% | 47.20% | 109.27 | 56.98 | 0 | 0 |
| 86c16f7317f0, v5 → CAB Short | 396 | 8 | 47.90% | 49.56% | 111.52 | 40.74 | 0 | 0 |

An independent instruction trace at the first OFF → ON measured 296860 ticks between CLI and STI on fft5 and 41 ticks on fft7 (2.88 GHz model timebase, about 103.08 and 0.014 µs). The old admission walk delayed ALNK and two IRQs ran before foreground resumed. The worker must complete its previous suffix by the end of the next prefix. The model reproduced the DMA deadline failure. The owner's reported suffix timeout itself still requires a board retest. Service publication, worker check and recovery policy are unchanged.

The LLFX image grew by 116 bytes to 19208. Instance state remains 84708 bytes. Both firmware profiles retain the same SRAM section sizes and 251780-byte application. The linear probe measured 24 codec frames including two DMA8 banks and the eight-frame NAM return.

In a wide-intermediate host check, an unrestricted 8× full-scale 82 Hz sine exceeded the factory Q20 skip sum range. At 100, limiting the boosted input to ±0.875 kept the factory sum within range on full-scale 41, 82 and 440 Hz, DC and polarity reversal probes. Strict v5 on a full-scale 82 Hz sine followed by positive and negative rails matched v4 at unity fed the bounded boosted samples bit-for-bit over 15360 frames. These tests cover the factory capture. Third-party weights can have different internal headroom.
