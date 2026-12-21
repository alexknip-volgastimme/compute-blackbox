# COMPUTE 0.7.1-usbdma

The installer pair uses 144a2317f678. The 0.7.0-midi baseline f37cecc2e6d6 is an ancestor of main 513c355. The intervening publication and MIC PRE changes contain no firmware changes. The [DMA3 integration check](../062-ui/README.md) still applies. No SDK, LLFX, preset file, minimum DMA or global limit changes. Application images grew from 265684 to 267136 bytes, leaving 9152 bytes on Legacy and 960 on Modern.

## Findings

A preset change or a library read parks ALNK. TIMER5 can see audio offline before the USB host suspends. Previously the second event did not change the combined online flag and left the old request set. The host test reproduced a capture or playback request of 4 or 8 with both streams disabled while suspended. The fix tracks bus state while parked. Suspend releases both reservations, resume respects the selected interfaces, and SET_INTERFACE zero closes the corresponding direction. MIDI alone requests zero. A DAW holding a silent interface open still pins DMA.

A stale dry peak could veto playback after capture had already accumulated 32 paired callbacks. Admission now prefers that current measurement. A pinned ADD could also fail on an isolated cold estimate even with a clean, measured dry version of the exact synchronous graph. The edit can use its measured window plus USB transfer costs. This excludes INPUT mixing, AUX, split, worker and tail paths. Target faults, budget vetoes and actual peaks still apply. The model reproduced the before/after differences with controlled costs. The specific WaveLab failure did **not** reproduce on the previous firmware in a normal close or hold sequence. Its bus state remains unknown.

## COMPUMULATOR strict

48 kHz, 360 MHz, 12000 frames, MINIMAL unless marked. All rows used DMA8 (166.67 µs). Peak IRQ times in µs. Paired entries give Legacy / Modern.

| Case | 0.7.0-midi | 0.7.1-usbdma |
| --- | ---: | ---: |
| POLY24 steady, USB MIDI only | 62.66 / 62.66 | 66.41 / 66.45 |
| POLY24 steady, duplex RAW DI + OFF | 63.51 / 63.51 | 66.95 / 66.95 |
| POLY24 steady, duplex OUTPUT + INPUT | — | 69.66 / 69.66 |
| POLY24 steady, duplex OUTPUT + OUTPUT | — | 69.81 / 69.81 |
| NAM → CAB Short | 115.37 / 115.37 | 115.15 / 116.40 |
| Empty boot → ADD POLY24, MIDI only | 102.18 / 102.18 | 97.09 / 97.09 |
| ADD with capture open | 115.40 / 109.15 | 104.18 / 104.18 |
| ADD with playback open | 110.68 / 111.93 | 109.45 / 109.45 |
| ADD with duplex open | 109.94 / 106.19 | 108.59 / 108.59 |
| ADD with duplex open, FIXED 8 | 109.93 / 109.93 | 108.58 / 108.58 |

Steady CPU0 IRQ occupancy for POLY24 went from 35.73% to 35.85% without USB Audio and from 36.27% to 36.23% with duplex. OUTPUT send with RETURN INPUT used 37.18%, with RETURN OUTPUT 37.07%. NAM → CAB Short went from 53.87% to 54.12%. Default steady WAV outputs matched byte for byte. Zero steady diagnostics or new DMA faults. The NAM warm-up counters already showed three faults on both versions before the measured interval and stayed constant.

A temporary host driver issued SET_INTERFACE alt 0 during warm-up, checked its ACK, then sent ED_TEMP at frame 1200 and library ADD at frame 5200. Capture close and playback close each gave mask 0, IRQ peak 95.99 µs on both profiles. Keeping capture open gave mask 4 and 104.14 µs. MIDI alone gave mask 0 and 95.86 µs. Both commands returned success in each case. The corresponding previous Legacy peaks were 99.71, 99.71, 104.10 and 99.71 µs. The strict driver expects packets even after intentional close and flags their absence. No runtime deadline misses occurred.

The existing NOR read parks audio during ADD. Strict reports masked completions and, with active USB, up to six empty IN tokens and five lost OUT packets on both versions. The admission decision itself leaves the original chain in place on refusal. A library load is still audible and should be done between takes.

## Checks and pedal acceptance

Run `make test` and `make m7-test` with Clang. The focused cases are in [usb_dma.h](../../../tests/usb_dma.h) and [m7.h](../../../tests/m7.h). They exercise partial and warmed measurements, target veto, suspend/resume, repeated interface changes, 44.1/48 kHz, NEW, the nine route combinations and headroom through Master.

On each pedal select MINIMAL and 360 MHz. Record POST GATE and OUTPUT separately. Stop recording in WaveLab and keep the device open. Create NEW EMPTY PRESET and add POLY24. Repeat after explicitly releasing the audio device with the USB cable still connected. Compare with FIXED 8 if refused. Record the current DMA, peak, error and whether playback and capture remained open. Physical acceptance is pending.
