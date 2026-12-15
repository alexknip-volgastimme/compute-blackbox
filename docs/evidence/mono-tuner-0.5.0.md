# COMPUTE 0.5.0 mono tuner and Auto Tap verification

The initial baseline was `4951c65`. Paired measurements use `c916166`, the latest upstream main before integration. The candidate is `cd4cb69a0edf`. Both builds use the same toolchain and production profiles.

## Tracking

YIN now starts lag calculations as soon as their input samples are available in the existing 1,024-sample buffer. The difference function compares 192 samples across the original span of 384 and varies the sample parity to reduce sensitivity to partial phase. Fractional minima use local curvature to distinguish a good short period from a shallow minimum at a stronger harmonic. Multi-cycle refinement remains in use for shorter periods.

The host regression covers 20–1500 Hz, guitar and bass including B0, stronger second and third harmonics, note changes, noisy attacks, weak and decaying signals, noise and silence, bends, vibrato and every A4 reference. Synthetic settled readings in the strict capture rounded to 0 cents on the target notes. Benchmarks used synthetic PCM.

## COMPUMULATOR

Both strict runs used the Legacy guest at 360 MHz, a 48 kHz input, 105,600 captured frames and DIGITAL DELAY TEMPO on CPU1. The sequence enters the tuner after audio is already running and then changes through E4, A4, B0, F6 and E2. The model consumed every block with zero late blocks, overwrites or gaps. Exact guest stack probing included both foreground and IRQ and captured the deepest foreground call during pre-existing DMA admission entering the tuner.

| Metric | Strict DMA8 | Strict DMA16 |
| --- | ---: | ---: |
| CPU0 firmware load, last one-second window (%) | 18 → 18 | 17 → 16 |
| IRQ share, full capture (%) | 6.676 → 7.130 | 4.809 → 5.137 |
| Peak IRQ, full capture (µs) | 35.137 → 40.137 | 41.477 → 43.466 |
| Minimum DMA slack (µs) | 131.523 → 126.523 | 291.849 → 289.861 |
| Mean IRQ while tuning (µs) | 11.536 → 12.139 | 17.220 → 17.710 |
| Peak IRQ while tuning (µs) | 20.645 → 25.558 | 27.659 → 30.759 |
| Maximum tuner foreground slice (µs) | 31.67 → 25.21 | 38.67 → 30.38 |
| CPU1 outside dispatcher (%) | 2.8377 → 2.8368 | 2.8378 → 2.8371 |
| CPU1 scheduled with dispatcher (%) | 4.885 → 4.930 | 4.882 → 4.935 |
| Peak completed wet job (µs) | 38.625 → 44.208 | 39.083 → 38.708 |

The CPU1 wake/scheduling metric includes polling in the dispatcher. Wet job time is the elapsed time around the LLFX process call on CPU1. Both figures complement the share of the capture spent executing outside the dispatcher. Physical measurements were unavailable.

## TAP and AUTO TAP

TAP opens after 300 ms. AUTO TAP starts 1,200 ms after the same initial press. The foreground uses the existing LCD inversion driver and observes quarter-note boundaries of Master Clock. An accepted Auto Tap attack anchors Master Clock to its audio sample and advances the phase by the processing delay. The host panel test covers an onset inside a DMA block, delayed handling, ignored attacks, MIDI priority, no global retrigger, phase and BPM on exit, and LCD commands with no repaint. The strict Auto Tap tests cover live input, input mute and ramp, and a ringing delay while newly arriving notes are muted.

## Size and release gate

| Resource | Baseline | Tuner only | Tuner with TAP |
| --- | ---: | ---: | ---: |
| App Flash payload, bytes, both profiles | 245148 | 245148 | 245372 |
| Static app SRAM, bytes, both profiles | 403512 | 403512 | 403512 |
| Tuner state, bytes | 2100 | 2096 | 2096 |
| CPU0 foreground / IRQ high-water, bytes | 2804 / 880 | 2804 / 880 | 2804 / 880 |
| CPU1 foreground / IRQ high-water, bytes | 120 / 256 | 120 / 256 | 120 / 256 |

In DMA8, E4 and A4 locked to partials with the baseline signals. The candidate first reported the expected pitch at 80.7 and 50.7 ms after the change respectively. B0 acquired at 70.7 ms instead of 110.7 ms. Stable updates came every 40–44 ms on the guitar notes in this capture and every 64 ms on B0, compared with 58–60 ms and 87 ms respectively.

The combined build reduced YIN slice time, but the model increased IRQ peaks and reduced DMA deadline margin. On DMA8 the overall peak was before tuner entry. Fewer calculations in YIN alone are insufficient to certify full-firmware resource parity. Timing on physical pedals and tests with instrument DI recordings are still outstanding.

Legacy and Modern candidate packages passed container, protected-partition and manifest digest checks. Both package files are retained locally. The release is blocked pending resolution of the strict timing regression. The candidate was held out of upstream main and production installation. The firmware version metadata was kept at `0.5.0-alpha`.
