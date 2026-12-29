# First HARDLAB DMA measurements

Windows USB MIDI, Black Box Legacy, APP protocol BlackBox_976, ABI 1.6, LIB6. Firmware base c5ad45b0. All measurements used 360 MHz and a 48 kHz DSP clock. [Diagnostic windows](hardlab.csv) and [matched comparisons](hardlab-parity.csv) contain only test metrics. See [procedure](../HARDLAB.md) and [pinned inputs](../../tools/hardlab/scenarios).

## Physical baseline

The original 0.9.7 test build f58d71c80fea reported MINIMAL, LLFX minimum 8, actual 128, CPU0 90%, USB Audio idle. Its retained boot history showed BLE off at initial admission. DMA8 was forecast at 5360/4000 ticks, above even the short direct allowance of 120%. DMA16 started directly at 8210/8000. Budget pressure led to DMA32, 64 and 128 at 1200, 1225 and 1242 ms after boot. Corresponding preceding paired demands were 7895/7987, 14968/15671 and 30083/31948. The subsequent recovery window exceeded the 85% guard. No additional qualification was run to obtain these data.

With the release image and external input uncontrolled, FIXED8 last-interval CPU0 readings were 9% for RAW, 17% for PLATFORM, 33% for Drive, 27% for parallel and 24% for SCHWARZLOCH. No window fault deltas in these five samples. POLY24 + ORGANOID + NEBELMASCHINE showed 69% and zero new misses in two samples, then 13 deadline misses in 60,511 pairs. Reclaim, service and IRQ counters rose by 12, 14 and 13. They can overlap. Recall failed outside one early window. These are observations without a deterministic input. Loading the heavier saved graph also caused faults outside the windows.

## Physical diagnostic build

Local 81f842bcca1b with the same loader. BLE mode 2, user-reported Chocolate connection, no BLE A/B. USB Audio closed except the audio series. A periodic burst of 96 signed PCM16 samples with a decaying three-cycle sine, level 128. Preset limit 80, gate off, default controls. Fixed tests used 1.5 s warmup, MINIMAL 2.6 s. Host MIDI polling stopped during steady measurement. The reported CPU0 handler duty is accumulated TIMER4 time divided by elapsed time. It excludes recorder and ISR tail. Percentile CSV values are bin lower edges. Bin 127 has no finite upper bound.

| Graph | FIXED8 duty | FIXED16 duty | Settled MINIMAL | Deadline misses in burst tests |
| --- | ---: | ---: | ---: | --- |
| RAW | 7.15% | 4.08% | 8 | 0 |
| PLATFORM v2 | 15.16% | 11.70% | 8 | 0 |
| KENTAUR v10 + PLATFORM v2 + CABINET v6 | 31.73% | 26.43% | 8 | 0 |
| KENTAUR and PLATFORM parallel | 25.30% | 21.08% | 8 | 0 |
| SCHWARZLOCH v12 | 22.51% | 18.43% | 8 | 0 |
| SPEKTRALMASCHINE v17 | 12.26% | 8.51% | 8 | 0 |
| POLY24 v18 + ORGANOID v7 + NEBELMASCHINE v18 | 93.88% incomplete | 77.73% | 16 | 10419 at 8, 8 and 9 at 16, 11 in MINIMAL |

- On POLY24 the first topology step predicted 4977/4000 for DMA8 against 4800 short-start ticks. It started at DMA16. The following additions saw a temporary floor of 16. The last demand estimate was 7488/7987 ticks. Recovery later recorded high load at 7072 ticks. No LLFX floor above 8 was declared. No probe ran on those direct decisions.
- FIXED8 registered its first service fault around 518 µs after measurement began, followed by TX reclaim. There were 479,704 of 480,000 requested frames at host stop. The matrix stopped here. FIXED16 and MINIMAL were independent investigations. On FIXED16 the first burst window had a p99.9 of 304–306.67 µs and a maximum of 345.46 µs against a nominal 333.33 µs period. Internal digital silence at FIXED16 yielded 61.40%, 271.67 µs maximum and zero misses. Input activity matters. The first-stage data cannot assign the cost to an individual module.
- A release PLATFORM sample taken after 1.5 s saw DMA16 with 362 ms remaining on the recovery timer. On diagnostic SCHWARZLOCH a cold fault on the empty graph caused an initial 16, a temporary floor held it there and the topology recheck at +2005 ms returned to 8. No stable false refusal of DMA8 was established.
- Three hot PLATFORM reloads in MINIMAL gave estimates of 2689, 1100 and 1190 ticks, and paired peaks of 45.83, 44.92 and 43.38 µs. Add-operation round trips including Editor reads took 94, 124 and 138 ms. These are host times with retained history. All three settled at 8. Changing gain 40 → 45 → 40 in MINIMAL, ten bypass round trips and ten scene round trips on FIXED8 also passed. Scene B had mask 0 and A had mask 1. The scene test processed 131888 of 240000 frames with DSP enabled. True cold XIP cost and power-cycle reproducibility remain open.
- On Drive FIXED8 the direct estimate was 3654 ticks (152.25 µs), paired maximum 72.75 µs and C IRQ maximum 69.67 µs. A forecast can include reservations. There was no measured qualification for this direct start. In a separate original-graph recall on release, actual qualification rejected 32 at 15536/15974 ticks and accepted 64 at 28295/31949 with a 90% budget.
- SCHWARZLOCH did no CPU1 work. SPEKTRALMASCHINE used 3750 completed jobs in 10 s at FIXED8, 11.02% estimated CPU1 job duty, zero reported wet misses or rejects. Two hardware cases were **NOT RUN**. NAM DUAL v5 contains the A2-Lite reference model. CAB IR v8 needs the Atlanta impulse in its library. The original device had no impulse and only seven free 3840-byte pages. The 29500-byte IR needs eight pages at transaction start, even with shared tail slack. The firmware reads the original footer CRC for factory gain. Truncating the file would change the fixture. No user assets were removed.

## USB Audio on the physical device

Windows WASAPI exclusive, independent low-level playback, no monitoring loop, USB Return INPUT and Send OUTPUT. Playback, capture and duplex all opened and closed at 48 and 44.1 kHz. No reported host or device XRUNs in the steady samples. Single direction tests are observations. Duplex showed a 500 Hz component of 128.01 and 127.99 PCM16 codes respectively on RAW, and 92.54 with PLATFORM at 48 kHz. At 48 kHz RAW C handler duties were 8.85%, 7.90% and 9.65% for playback, capture and duplex. Closed RAW with the internal burst measured 7.15%. Source and service differences preclude attributing this entire delta to USB. No DI file, analog latency or ADC/DAC test was performed.

## COMPUMULATOR strict replay

Identical diagnostic application, module bytes, default controls, DSP clock, actual DMA, warmup setting and internal PCM tables. Model boot used a new graph with BLE off. The model controls came from the scenario and were not independently read back. Physical runs reused the connected device and hot graph state. The model delivered one handler per DMA pair. The hardware delivered close to two in healthy windows. Compare accumulated handler time per pair, including scheduler and service work.

| Case | Hardware µs/pair | COMPUMULATOR µs/pair | Hardware minus model |
| --- | ---: | ---: | ---: |
| RAW 8 | 11.89 | 5.57 | +6.32 |
| PLATFORM 8 | 25.22 | 14.92 | +10.30 |
| Drive 8 | 52.80 | 34.59 | +18.21 |
| Parallel 8 | 42.09 | 27.08 | +15.01 |
| SCHWARZLOCH 8 | 37.45 | 22.08 | +15.37 |
| SPEKTRALMASCHINE 8 | 20.40 | 10.34 | +10.06 |
| POLY chain 16, burst | 258.67 | 171.10 | +87.57 |
| POLY chain 16, silence | 204.34 | 132.06 | +72.28 |

The model missed all eight deadline violations in the paired POLY burst comparison. It matched all 3750 worker completions on SPEKTRALMASCHINE. Subtracting RAW leaves a Drive increment of 40.91 µs on device versus 29.02 µs in the model. This is an incremental chain cost estimate. It includes changes in cache behavior, scheduling and routing. A single constant IRQ correction would leave substantial error.

### Model-only NAM cold boot checks

Separate strict captures used the default 12000-frame model input, 2600 ms warmup and the same diagnostic firmware. Each run confirmed all slots enabled, 1500 NAM jobs, bound Atlanta IR, Long off and zero late or overwritten blocks. The vibe variant uses ROTOVIBE v4, the current optical UNI-VIBE ID 0x55564231, at 100% stereo.

| Model graph | Mode | Actual DMA | CPU0 IRQ | Peak µs | Admission attempts |
| --- | --- | ---: | ---: | ---: | ---: |
| NAM + CAB Short | FIXED8 | 8 | 51.07% | 101.44 | 1 passed |
| NAM + CAB Short | FIXED16 | 16 | 64.81% | 248.43 | 0 |
| NAM + CAB Short | MINIMAL | 8 | 54.26% | 108.88 | 0 |
| Stereo vibe + NAM + CAB Short | FIXED8 | 8 | 56.77% | 109.97 | 1 passed |
| Stereo vibe + NAM + CAB Short | FIXED16 | 16 | 70.13% | 275.48 | 1 passed |
| Stereo vibe + NAM + CAB Short | MINIMAL | 8 | 56.80% | 121.72 | 0 |

## Instrumentation cost and recovery

Compared with local PI32 LLVM 23 control 2c4cf38138c1, the diagnostic application grew from 273196 to 275640 bytes. XIP text increased 2416 bytes, RAM text 28 bytes, data unchanged, BSS +2384 bytes. The LLFX bank base moved +32 bytes and BSS ends 352 bytes below 0x1c20000. Strict 12000-frame default-input POLY runs gave 55.936% / 122.74 µs control versus 55.957% / 120.40 µs diagnostic idle. This comparison includes layout differences. Physical RAW measured 0.067 µs table fetch per pair and 0.427 µs recorder body per IRQ. These timings exclude branches, code placement and some bookkeeping. The control image was never installed on hardware.

The exact original OTA reconnected as f58d71c80fea. A full export while running the original loaded graph hit a storage resume failure at DMA128. Temporary empty RAM operation restarted audio and enabled full stored-data verification. Original recall passed at DMA64, with a later pressure request blocked by a DMA128 history veto. Original preset, scene, modules and settings were restored. The adaptive state differed. No library rewrite was needed.

Next isolate RX/TX interrupt phasing in the model, test incremental module costs against both silence and the burst, and reproduce the storage pause/resume failure with a public fixture. Measure IRQ wrapper, cache, LCD and BLE effects independently before considering threshold changes. No scheduler, buffer, admission limit, floor or clock policy change is justified by this evidence.
