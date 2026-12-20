# Split/Merge verification · 0.6.0-parallel

## Method

Legacy COMPUMULATOR strict at 360 MHz, 48 kHz, the same built-in impulse and signal, 12,000 capture frames per run. These figures describe the model. Physical latency, sustained USB with radio traffic and listening tests remain open. The comparison uses the current main source at `3b8bc1495508` and paired build `b624441c55c6`. Both sides use the same published module files and settings. The light, six-effect and sixteen-effect fixtures start with exactly 51,200 processed frames in slot 0 to align LFO phase across boots and avoid the startup mute.

- Light uses KENTAUR and MISTRESS.
- NAM uses NAM-DUAL and CAB-IR Short with Atlanta. Heavy adds DDLY and SCHWARZLOCH.
- Six uses STEREOTOOL, KENTAUR, MISTRESS, 3 BAND EQ, CE CHORUS and STEREOTOOL.
- MIN means adaptive MINIMAL. Numeric modes request FIXED. The DMA column gives the actual block size. Latency is the strict impulse detector in frames. Heavy has a nonzero background. Each Heavy run was repeated without the impulse. Latency for this graph is the first difference of at least 1,024 PCM24 units from that reference, using the same threshold as the ordinary detector.

## Serial

Each pair shows base → release. All 14 output hashes and the final and peak DMA sizes match. CPU0 IRQ duty and peak decreased throughout. CPU1 scheduled time changed by −0.0813 to +0.0222 percentage points in this table. No worker missed a deadline in these captures. The release comparison uses NAM → CAB Short at DMA16 to exercise both processors. The release workload passes all timing limits with exact PCM. Applying the same zero-growth criterion to each extra capture independently gives exceptions on CPU1. Empty, Light and Six spend zero CPU1 time outside the mailbox dispatcher. Its scheduled share increases by 0.0104 percentage points on Empty DMA16. Heavy MINIMAL increases by 0.0222 points, including 0.0159 outside the dispatcher. These are measured differences at the same clock. There is no CPU allowance in the release command.

| Graph | Mode | DMA | CPU0 IRQ % | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|
| Empty | MIN | 8 | 3.56 → 3.38 | 15.53 → 11.81 | 151.14 → 154.86 | 1.93 → 1.94 | 16 |
| Empty | 8 | 8 | 3.55 → 3.37 | 15.51 → 11.79 | 151.15 → 154.88 | 1.93 → 1.94 | 16 |
| Empty | 16 | 16 | 2.15 → 1.97 | 16.35 → 12.63 | 316.53 → 320.71 | 1.93 → 1.94 | 32 |
| Light | MIN | 8 | 14.36 → 13.73 | 42.18 → 31.60 | 124.49 → 135.07 | 2.00 → 2.01 | 16 |
| Light | 8 | 8 | 14.35 → 13.72 | 42.16 → 31.58 | 124.50 → 135.08 | 2.00 → 2.01 | 16 |
| Light | 16 | 16 | 12.10 → 11.60 | 58.07 → 47.36 | 275.26 → 285.97 | 1.99 → 2.01 | 32 |
| NAM | MIN | 8 | 54.22 → 53.77 | 116.85 → 104.34 | 49.82 → 62.32 | 52.08 → 52.07 | 41 |
| NAM | 8 | 8 | 54.21 → 53.84 | 116.83 → 104.33 | 49.84 → 62.33 | 52.08 → 52.08 | 41 |
| NAM | 16 | 16 | 64.83 → 64.48 | 237.48 → 229.53 | 95.85 → 103.80 | 39.30 → 39.22 | 57 |
| Heavy | MIN | 16 | 75.96 → 75.32 | 271.00 → 261.71 | 62.33 → 71.62 | 39.22 → 39.24 | 57 |
| Heavy | 16 | 16 | 75.96 → 75.31 | 279.98 → 259.08 | 53.34 → 74.25 | 39.23 → 39.24 | 57 |
| Six | MIN | 8 | 20.32 → 19.38 | 49.64 → 38.37 | 117.02 → 128.30 | 2.03 → 2.05 | 16 |
| Six | 8 | 8 | 20.30 → 19.37 | 49.61 → 38.36 | 117.05 → 128.31 | 2.03 → 2.05 | 16 |
| Six | 16 | 16 | 16.92 → 16.29 | 76.42 → 60.34 | 256.26 → 272.99 | 2.03 → 2.05 | 32 |

## Longer Serial captures

Repeating the input eight times for a continuous 96,000-frame capture reproduced the small CPU1 increases. Both output hashes matched their references. Both stayed at DMA16 with no diagnostics or worker misses.

| Graph | CPU0 IRQ % | Peak µs | Min slack µs | CPU1 scheduled % | CPU1 outside dispatcher % |
|---|---:|---:|---:|---:|---:|
| Empty FIXED 16 | 2.17 → 1.95 | 16.35 → 15.22 | 316.53 → 318.11 | 1.8579 → 1.8699 | 0 → 0 |
| Heavy MINIMAL | 75.91 → 75.35 | 284.61 → 269.16 | 48.72 → 64.17 | 39.2194 → 39.2417 | 37.3545 → 37.3702 |

## Additional Serial checks

These four matched captures use the six-effect stress presets described below. Runs without USB use 51,200 processed frames before capture. USB runs use 81,920 frames with attachment at 1,100 ms. Pitch uses MINIMAL and 44.1 kHz. Harm uses FIXED 8 and 48 kHz. The nominal signal is identical to the comparison above. All four audio hashes match. The scheduled CPU1 deltas without USB are +0.0068 points for Pitch and +0.0004 for Harm. Duplex reduces this measure by 0.0686 and 0.0924 points respectively.

| Chain | USB | DMA | CPU0 IRQ % | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|
| Pitch | Off | 8 | 53.48 → 52.64 | 106.75 → 106.65 | 59.91 → 60.02 | 26.09 → 26.09 | 273 |
| Pitch | Duplex | 8 | 54.96 → 53.94 | 116.15 → 105.84 | 50.51 → 60.81 | 26.16 → 26.10 | 232 |
| Harm | Off | 8 | 55.86 → 55.13 | 113.67 → 109.24 | 52.23 → 56.84 | 26.11 → 26.11 | 17 |
| Harm | Duplex | 8 | 56.95 → 56.43 | 111.95 → 109.49 | 54.72 → 57.16 | 26.19 → 26.09 | 17 |

## Parallel

Two uses one light effect per lane. Multi puts the middle four of Six in two lanes with two effects each, 37% B, leaving both STEREOTOOL instances common. Dry keeps both light effects in A. The Δ column compares against the same effects in Serial on this build. Aligned runs NAM in A with B at 100% Dry. Tails uses DDLY and ROOM at 65% B, switching scenes to bypass both and back. Long CAB uses Atlanta in A and HALL in B. Full uses sixteen enabled STEREOTOOL instances with one each in PRE and POST and seven per branch.

| Graph | Mode | DMA | CPU0 IRQ % | Δ pp | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Two | MIN | 8 | 15.72 | +1.99 | 51.15 | 115.52 | 2.00 | 16 |
| Two | 8 | 8 | 15.71 | +1.99 | 51.13 | 115.54 | 2.00 | 16 |
| Two | 16 | 16 | 13.58 | +1.98 | 68.79 | 264.54 | 2.00 | 32 |
| Multi | MIN | 8 | 21.38 | +1.99 | 60.64 | 106.01 | 2.04 | 16 |
| Multi | 8 | 8 | 21.36 | +1.99 | 60.63 | 106.03 | 2.04 | 16 |
| Multi | 16 | 16 | 18.22 | +1.94 | 84.36 | 248.97 | 2.04 | 32 |
| Dry | MIN | 8 | 15.73 | +2.00 | 51.17 | 115.50 | 2.00 | 16 |
| Dry | 8 | 8 | 15.72 | +2.01 | 51.15 | 115.51 | 2.00 | 16 |
| Dry | 16 | 16 | 13.59 | +1.98 | 68.81 | 264.52 | 2.00 | 32 |
| Aligned | MIN | 8 | 47.03 | — | 93.73 | 72.93 | 45.82 | 24 |
| Aligned | 8 | 8 | 47.02 | — | 93.72 | 72.95 | 45.82 | 24 |
| Aligned | 16 | 16 | 51.90 | — | 187.51 | 145.82 | 39.25 | 40 |
| Tails | MIN | 8 | 9.99 | — | 48.53 | 116.88 | 9.50 | 16 |
| Tails | 8 | 8 | 9.98 | — | 46.01 | 96.87 | 9.50 | 16 |
| Tails | 16 | 16 | 7.86 | — | 63.18 | 270.15 | 9.49 | 32 |
| Long CAB | MIN | 8 | 22.39 | — | 72.46 | 94.21 | 33.26 | 16 |
| Long CAB | 8 | 8 | 22.38 | — | 72.44 | 94.23 | 33.26 | 16 |
| Long CAB | 16 | 16 | 19.75 | — | 88.32 | 245.01 | 33.35 | 32 |
| Full | MIN | 8 | 11.87 | — | 30.87 | 135.79 | 1.93 | 16 |
| Full | 8 | 8 | 11.83 | — | 32.09 | 134.57 | 1.93 | 16 |
| Full | 16 | 16 | 7.05 | — | 34.43 | 298.90 | 1.94 | 32 |

## Streaming and edits

| Graph | Direction | Hz | DMA | CPU0 IRQ % | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Long CAB | Duplex | 48000 | 16 | 20.38 | 97.84 | 235.49 | 33.40 | 32 |
| Long CAB | Duplex | 48000 | 8 | 23.10 | 79.53 | 87.13 | 33.28 | 16 |
| Two | Duplex | 44100 | 16 | 14.17 | 75.06 | 258.28 | 7.32 | 32 |
| Two | Duplex | 48000 | 16 | 14.17 | 76.31 | 257.03 | 7.54 | 32 |
| Two | Capture | 44100 | 16 | 14.10 | 74.87 | 258.45 | 4.54 | 32 |
| Two | Capture | 48000 | 16 | 14.10 | 74.87 | 258.46 | 4.76 | 32 |
| Two | Playback | 44100 | 16 | 13.85 | 74.06 | 259.26 | 4.88 | 32 |
| Two | Playback | 48000 | 16 | 13.85 | 72.81 | 260.52 | 4.88 | 32 |
| Two | Duplex | 44100 | 8 | 16.40 | 52.00 | 114.65 | 7.30 | 16 |
| Two | Duplex | 48000 | 8 | 16.40 | 50.75 | 115.91 | 7.52 | 16 |
| Two | Capture | 44100 | 8 | 16.29 | 55.54 | 111.12 | 4.54 | 16 |
| Two | Capture | 48000 | 8 | 16.29 | 55.54 | 111.12 | 4.76 | 16 |
| Two | Playback | 44100 | 8 | 16.06 | 56.44 | 109.93 | 4.86 | 16 |
| Two | Playback | 48000 | 8 | 16.06 | 56.44 | 109.73 | 4.86 | 16 |

The matrix covers 23 baseline and 49 candidate runs, plus the four Heavy references and four live replays. The nominal captures had zero late, masked and overwritten blocks, DMA gap frames, SPL drops, new DMA faults, worker misses or CPU1 faults. All requested USB directions delivered 250 packets per capture without lost playback packets or underruns. The host model separately exercises 44.1/48 kHz capture, playback and duplex at DMA8/16. USB ASRC can use an idle worker in Parallel. NAM, wet owners, retained tails, active long CAB phases and pending work still take priority. USBMASCHINE v2 retains the existing single-owner constraints for each AUX endpoint.

A separate revision-checked SysEx replay starts in Serial, creates two branches, changes Balance to 100% B and returns to Serial during playback. Host checks cover normalized mixing, opposite channels, wide rails, bypass, the ramp, virtual blocks, boundary preview and cancel, assignment permutation, legacy import, missing modules and save/recall. The admission suite deliberately injects faults. A replacement in B at 37% was rejected with status 6. The prior slot CRC and state address, enabled mask, Parallel mode and DMA8 remained intact. All eight diagnostics were confined to the injected fault window. These counters are separate from the nominal captures.

### USB at boot

In additional Serial stress tests on both main and this release, immediately requesting IN and OUT at enumeration failed on two six-effect presets. The model reports both endpoints closed. These runs are outside the nominal USB table. The first uses KENTAUR, RITMIK AMP, CAB-IR Long, POLY PITCH, NEBELMASCHINE and SCHWARZLOCH at 44.1 kHz. The second substitutes POLYHARM at 48 kHz. With IN requested at enumeration and OUT opened at 1,000 ms on the second preset, playback delivered 250 packets and capture remained closed. Attaching at 1,100 ms and measuring after 2,200 ms gave duplex on both presets. On hardware, check opening the audio device once the preset is ready and reopening it after an early refusal.

The bypass reference predates panel metadata. The release checker uses the four LLFX binaries from the pinned 0.2.2 checkout on both sides for this comparison. Current LLFX are exercised separately in the strict matrix.

## Space and reproduction

Application 262,328 → 267,052 bytes. Free XIP by linker map is 9,236 bytes on Legacy and 1,044 on Modern. The Legacy comparison has no SRAM section growth, including the 253,952-byte FX pool and the 19,136-byte FX state section. The 124 compared module images and their state sizes are unchanged. The shared stereo scratch and two eight-frame alignment histories fit within the old routing reserve. The LLFX ABI remains 1.4 and Flash layout remains LIB5.

For the four extra Serial runs generate the JSON with `tools/compumulator/profile_dsp.py` using `scenario("full-pitch", "minimal")` or `scenario("full-harm", 8)`. Set `slot0_warmup_frames` as listed above. For duplex add `usb_attach_ms = 1100` and pass `--usb-capture --usb-playback --usb-rate 44100 --warmup-ms 2200` for Pitch or use 48000 for Harm. Use the same JSON file for both images so the paths in the scenario hash match.

Build both Legacy worktrees using `sh tools/build.sh m12-unified`. Keep each FWSC with its matching ELF. Run the following in the candidate checkout with fresh output directories. Only application growth and the corresponding Flash loss get an explicit feature allowance. General budgets stay unchanged.

```sh
python3 tests/split_merge.py "$BASE_FWSC" /tmp/split-base
python3 tests/split_merge.py "$HEAD_FWSC" /tmp/split-head /tmp/split-base
printf '%s\n' '{"appBytes":4724,"flashHeadroomLossBytes":4724}' > /tmp/parallel-flash.json
python3 tools/agent_checks.py release --profile m12-unified --base 3b8bc1495508ddbc3a428b55ace3e26e80082d21 --scenario /tmp/split-base/nam-16.json --exact-pcm --limits /tmp/parallel-flash.json
```
