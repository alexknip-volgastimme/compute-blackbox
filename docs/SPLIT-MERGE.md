# Split/Merge verification · 0.6.0-parallel

## Method

Legacy COMPUMULATOR strict at 360 MHz, 48 kHz, the same built-in impulse and signal, 12,000 capture frames per run. These figures describe the model. Physical latency, sustained USB with radio traffic and listening tests remain open. The comparison uses the current main source at `3b8bc1495508` and paired build `5d80b381524c`. Both sides use the same published module files and settings. The light, six-effect and sixteen-effect fixtures start with exactly 51,200 processed frames in slot 0 to align LFO phase across boots and avoid the startup mute.

- Light uses KENTAUR and MISTRESS.
- NAM uses NAM-DUAL and CAB-IR Short with Atlanta. Heavy adds DDLY and SCHWARZLOCH.
- Six uses STEREOTOOL, KENTAUR, MISTRESS, 3 BAND EQ, CE CHORUS and STEREOTOOL.
- MIN means adaptive MINIMAL. Numeric modes request FIXED. The DMA column gives the actual block size. Latency is the strict impulse detector in frames. Heavy has a nonzero background. Each Heavy run was repeated without the impulse. Latency for this graph is the first difference of at least 1,024 PCM24 units from that reference, using the same threshold as the ordinary detector.

## Serial

Each pair shows base → release. All 14 output hashes and the final and peak DMA sizes match. CPU0 IRQ duty and peak decreased throughout. CPU1 scheduled time changed by −0.066 to +0.030 percentage points. No worker missed a deadline in these captures.

| Graph | Mode | DMA | CPU0 IRQ % | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|
| Empty | MIN | 8 | 3.56 → 3.35 | 15.53 → 9.30 | 151.14 → 157.37 | 1.93 → 1.90 | 16 |
| Empty | 8 | 8 | 3.55 → 3.34 | 15.51 → 9.29 | 151.15 → 157.37 | 1.93 → 1.90 | 16 |
| Empty | 16 | 16 | 2.15 → 1.93 | 16.35 → 10.13 | 316.53 → 323.20 | 1.93 → 1.90 | 32 |
| Light | MIN | 8 | 14.36 → 14.32 | 42.18 → 34.54 | 124.49 → 132.13 | 2.00 → 1.96 | 16 |
| Light | 8 | 8 | 14.35 → 14.30 | 42.16 → 34.52 | 124.50 → 132.15 | 2.00 → 1.96 | 16 |
| Light | 16 | 16 | 12.10 → 12.06 | 58.07 → 50.30 | 275.26 → 283.03 | 1.99 → 1.96 | 32 |
| NAM | MIN | 8 | 54.22 → 54.17 | 116.85 → 102.98 | 49.82 → 62.86 | 52.08 → 52.08 | 41 |
| NAM | 8 | 8 | 54.21 → 54.18 | 116.83 → 101.99 | 49.84 → 64.52 | 52.08 → 52.09 | 41 |
| NAM | 16 | 16 | 64.83 → 64.83 | 237.48 → 225.52 | 95.85 → 107.80 | 39.30 → 39.24 | 57 |
| Heavy | MIN | 16 | 75.96 → 75.88 | 271.00 → 259.87 | 62.33 → 73.45 | 39.22 → 39.25 | 57 |
| Heavy | 16 | 16 | 75.96 → 75.88 | 279.98 → 262.90 | 53.34 → 69.58 | 39.23 → 39.24 | 57 |
| Six | MIN | 8 | 20.32 → 20.30 | 49.64 → 43.16 | 117.02 → 123.49 | 2.03 → 1.99 | 16 |
| Six | 8 | 8 | 20.30 → 20.29 | 49.61 → 43.14 | 117.05 → 123.52 | 2.03 → 1.99 | 16 |
| Six | 16 | 16 | 16.92 → 16.91 | 76.42 → 65.07 | 256.26 → 268.26 | 2.03 → 2.00 | 32 |

## Parallel

Two uses one light effect per lane. Multi puts the middle four of Six in two lanes with two effects each, 37% B, leaving both STEREOTOOL instances common. Dry keeps both light effects in A. The Δ column compares against the same effects in Serial on this build. Aligned runs NAM in A with B at 100% Dry. Tails uses DDLY and ROOM at 65% B, switching scenes to bypass both and back. Long CAB uses Atlanta in A and HALL in B. Full uses sixteen enabled STEREOTOOL instances with one each in PRE and POST and seven per branch.

| Graph | Mode | DMA | CPU0 IRQ % | Δ pp | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Two | MIN | 8 | 15.57 | +1.26 | 49.09 | 117.58 | 1.97 | 16 |
| Two | 8 | 8 | 15.56 | +1.26 | 49.16 | 117.50 | 1.97 | 16 |
| Two | 16 | 16 | 13.30 | +1.23 | 66.73 | 266.60 | 1.97 | 32 |
| Multi | MIN | 8 | 21.52 | +1.22 | 55.38 | 111.28 | 2.01 | 16 |
| Multi | 8 | 8 | 21.51 | +1.23 | 55.36 | 111.31 | 2.01 | 16 |
| Multi | 16 | 16 | 18.08 | +1.17 | 79.09 | 254.25 | 2.01 | 32 |
| Dry | MIN | 8 | 15.58 | +1.26 | 47.86 | 118.80 | 1.97 | 16 |
| Dry | 8 | 8 | 15.57 | +1.26 | 47.84 | 118.82 | 1.97 | 16 |
| Dry | 16 | 16 | 13.30 | +1.24 | 65.50 | 267.83 | 1.97 | 32 |
| Aligned | MIN | 8 | 46.89 | — | 89.98 | 76.69 | 45.93 | 24 |
| Aligned | 8 | 8 | 46.88 | — | 89.96 | 76.71 | 45.92 | 24 |
| Aligned | 16 | 16 | 51.88 | — | 183.76 | 149.56 | 39.24 | 40 |
| Tails | MIN | 8 | 10.22 | — | 54.87 | 111.79 | 9.49 | 16 |
| Tails | 8 | 8 | 10.21 | — | 53.61 | 94.26 | 9.49 | 16 |
| Tails | 16 | 16 | 8.10 | — | 64.99 | 268.34 | 9.49 | 32 |
| Long CAB | MIN | 8 | 22.90 | — | 77.70 | 88.96 | 33.35 | 16 |
| Long CAB | 8 | 8 | 22.89 | — | 77.68 | 88.99 | 33.36 | 16 |
| Long CAB | 16 | 16 | 20.28 | — | 93.56 | 239.76 | 33.45 | 32 |
| Full | MIN | 8 | 12.59 | — | 34.17 | 132.49 | 1.89 | 16 |
| Full | 8 | 8 | 12.54 | — | 34.15 | 132.51 | 1.89 | 16 |
| Full | 16 | 16 | 7.52 | — | 37.74 | 295.59 | 1.89 | 32 |

## Streaming and edits

| Graph | Direction | Hz | DMA | CPU0 IRQ % | Peak µs | Min slack µs | CPU1 % | Latency |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Long CAB | Duplex | 48000 | 16 | 21.16 | 110.55 | 222.78 | 33.48 | 32 |
| Long CAB | Duplex | 48000 | 8 | 23.88 | 91.03 | 75.64 | 33.36 | 16 |
| Two | Duplex | 44100 | 16 | 13.97 | 79.25 | 254.08 | 7.33 | 32 |
| Two | Duplex | 48000 | 16 | 13.97 | 78.00 | 255.34 | 7.55 | 32 |
| Two | Capture | 44100 | 16 | 13.92 | 76.60 | 256.74 | 4.54 | 32 |
| Two | Capture | 48000 | 16 | 13.92 | 76.60 | 256.73 | 4.76 | 32 |
| Two | Playback | 44100 | 16 | 13.68 | 75.75 | 257.58 | 4.87 | 32 |
| Two | Playback | 48000 | 16 | 13.68 | 74.54 | 258.79 | 4.87 | 32 |
| Two | Duplex | 44100 | 8 | 16.36 | 53.78 | 112.89 | 7.31 | 16 |
| Two | Duplex | 48000 | 8 | 16.36 | 54.91 | 111.12 | 7.52 | 16 |
| Two | Capture | 44100 | 8 | 16.25 | 58.52 | 108.14 | 4.54 | 16 |
| Two | Capture | 48000 | 8 | 16.25 | 58.52 | 108.15 | 4.76 | 16 |
| Two | Playback | 44100 | 8 | 16.02 | 56.88 | 109.78 | 4.89 | 16 |
| Two | Playback | 48000 | 8 | 16.02 | 56.88 | 109.79 | 4.89 | 16 |

The matrix covers 23 baseline and 49 candidate runs, plus the four Heavy references and four live replays. The nominal captures had zero late, masked and overwritten blocks, DMA gap frames, SPL drops, new DMA faults, worker misses or CPU1 faults. All requested USB directions delivered 250 packets per capture without lost playback packets or underruns. The host model separately exercises 44.1/48 kHz capture, playback and duplex at DMA8/16. USB ASRC can use an idle worker in Parallel. NAM, wet owners, retained tails, active long CAB phases and pending work still take priority. USBMASCHINE v2 retains the existing single-owner constraints for each AUX endpoint.

A separate revision-checked SysEx replay starts in Serial, creates two branches, changes Balance to 100% B and returns to Serial during playback. Host checks cover normalized mixing, opposite channels, wide rails, bypass, the ramp, virtual blocks, boundary preview and cancel, assignment permutation, legacy import, missing modules and save/recall. The admission suite deliberately injects faults. A replacement in B at 37% was rejected with status 6. The prior slot CRC and state address, enabled mask, Parallel mode and DMA8 remained intact. All eight diagnostics were confined to the injected fault window. These counters are separate from the nominal captures.

### USB at boot

In additional Serial stress tests on both main and this release, immediately requesting IN and OUT at enumeration failed on two six-effect presets. The model reports both endpoints closed. These runs are outside the nominal USB table. The first uses KENTAUR, RITMIK AMP, CAB-IR Long, POLY PITCH, NEBELMASCHINE and SCHWARZLOCH at 44.1 kHz. The second substitutes POLYHARM at 48 kHz. With IN requested at enumeration and OUT opened at 1,000 ms on the second preset, playback delivered 250 packets and capture remained closed. Attaching at 1,100 ms and measuring after 2,200 ms gave duplex on both presets. On hardware, check opening the audio device once the preset is ready and reopening it after an early refusal.

The bypass reference predates panel metadata. The release checker uses the four LLFX binaries from the pinned 0.2.2 checkout on both sides for this comparison. Current LLFX are exercised separately in the strict matrix.

## Space and reproduction

Application 262,328 → 267,020 bytes. Free XIP by linker map is 9,268 bytes on Legacy and 1,076 on Modern. The Legacy comparison has no SRAM section growth, including the 253,952-byte FX pool and the 19,136-byte FX state section. The 124 compared module images and their state sizes are unchanged. The shared stereo scratch and two eight-frame alignment histories fit within the old routing reserve. The LLFX ABI remains 1.4 and Flash layout remains LIB5.

Build both Legacy worktrees using `sh tools/build.sh m12-unified`. Keep each FWSC with its matching ELF. Run the following in the candidate checkout with fresh output directories. Only application growth and the corresponding Flash loss get an explicit feature allowance. General budgets stay unchanged.

```sh
python3 tests/split_merge.py "$BASE_FWSC" /tmp/split-base
python3 tests/split_merge.py "$HEAD_FWSC" /tmp/split-head /tmp/split-base
printf '%s\n' '{"appBytes":4692,"flashHeadroomLossBytes":4692}' > /tmp/parallel-flash.json
python3 tools/agent_checks.py release --profile m12-unified --base 3b8bc1495508ddbc3a428b55ace3e26e80082d21 --exact-pcm --limits /tmp/parallel-flash.json
```
