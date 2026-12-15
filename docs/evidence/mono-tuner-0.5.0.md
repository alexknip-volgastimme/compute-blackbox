# COMPUTE 0.5.0 mono tuner and Auto Tap verification

The initial baseline was `4951c65`. Paired measurements use `c916166`, the latest upstream main before integration. The initial candidate was `cd4cb69a0edf`. The final installable firmware is `71d0818c462a`. Both builds use the same toolchain and production profiles.

## Tracking

YIN now starts lag calculations as soon as their input samples are available in the existing 1,024-sample buffer. The difference function compares 192 samples across the original span of 384 and varies the sample parity to reduce sensitivity to partial phase. Fractional minima use local curvature to distinguish a good short period from a shallow minimum at a stronger harmonic. Multi-cycle refinement remains in use for shorter periods.

The host regression covers 20–1500 Hz, guitar and bass including B0, stronger second and third harmonics, note changes, noisy attacks, weak and decaying signals, noise and silence, bends, vibrato and every A4 reference. Synthetic settled readings in the strict capture rounded to 0 cents on the target notes. Benchmarks used synthetic PCM.

## COMPUMULATOR

Both strict runs used the Legacy guest at 360 MHz, a 48 kHz input, 105,600 captured frames and DIGITAL DELAY TEMPO on CPU1. The sequence enters the tuner after audio is already running and then changes through E4, A4, B0, F6 and E2. The model consumed every block with zero late blocks, overwrites or gaps. Exact guest stack probing included both foreground and IRQ and captured the deepest foreground call during pre-existing DMA admission entering the tuner.

| Metric | Baseline DMA8 | Initial DMA8 | Final DMA8 |
| --- | ---: | ---: | ---: |
| Peak IRQ (µs) | 35.137 | 40.137 | 22.637 |
| Minimum DMA slack (µs) | 131.523 | 126.523 | 144.026 |
| Mean IRQ before tuner entry (µs) | 10.473 | 11.530 | 10.500 |
| Peak IRQ while tuning (µs) | 20.645 | 25.558 | 14.819 |
| IRQ share, full capture (%) | 6.676 | 7.130 | 6.436 |
| Maximum tuner foreground slice (µs) | 31.67 | 25.21 | 22.67 |
| CPU1 outside dispatcher (%) | 2.8377 | 2.8368 | 2.8369 |

The worst DMA8 interrupt contained 20 XIP misses in the baseline and 24 in the initial candidate. The remaining IRQ cost was exactly 29,195 model ticks in both. Each miss costs 3,600 model ticks at 360 MHz, so the four extra misses account for all 5 µs. Both peaks preceded tuner entry and TAP was idle. In the first 35,000 frames the baseline had 410 IRQ XIP misses and the initial candidate had 4,051. The old and initial ELF placed the starts of `dma_callback` at 0x02024e86 and 0x02024f64. In the initial image, active callback lines overlapped the IIS handler, `m3_dma_transfer` and `adaptive_observe` in sets 63 and 66.

The final linker script places the unchanged `dma_callback` at 0x02000158 in both production profiles. Its cache sets are 5–15. The IIS handler uses sets 63–66 and the adaptive observer uses 76–88. The linker change preserves the code size, room for LLFX, and the Flash and SRAM regions. The final pre-tuner mean differs from baseline by 0.027 µs, about 0.016 percentage points of one DMA8 period.

The Modern guest with the 0x6000 XIP offset reported a 22.637 µs peak and 144.017 µs minimum slack. The stock COMPUMULATOR engine in Strict DMA16 reported a 32.727 µs peak and 300.483 µs minimum slack for the final Legacy build, compared with 41.477 and 291.849 µs at baseline. The maximum measured DMA16 tuner slice fell from 38.67 to 25.42 µs. The model reproduced the XIP timing mechanism. Physical measurements are outstanding.

## TAP and AUTO TAP

TAP opens after 300 ms. AUTO TAP starts 1,200 ms after the same initial press. The foreground uses the existing LCD inversion driver and observes quarter-note boundaries of Master Clock. An accepted Auto Tap attack anchors Master Clock to its audio sample and advances the phase by the processing delay. The host panel test covers an onset inside a DMA block, delayed handling, ignored attacks, MIDI priority, no global retrigger, phase and BPM on exit, and LCD commands with no repaint. The strict Auto Tap tests cover live input, input mute and ramp, and a ringing delay while newly arriving notes are muted. The final release was also compared with baseline on the same live input and active CPU1 delay at Strict DMA8. Between frames 19,000 and 33,000 both were in TAP. Mean IRQ was 10.382 → 10.414 µs and the peak was 13.148 µs in both. Between frames 61,500 and 96,000 both were in AUTO TAP. Mean IRQ was 11.971 → 11.982 µs and the peak was 18.108 → 14.800 µs. Foreground panel, display and Auto Tap processing together accounted for 0.432 ms of sampled CPU0 time in the final 2.21-second capture. The baseline panel accounted for 0.436 ms. The model reported zero DMA faults, overruns or late blocks. The two attacks 600 ms apart set 100 BPM, retained on exit.

## Size and acceptance

| Resource | Baseline | Tuner only | Tuner with TAP |
| --- | ---: | ---: | ---: |
| App Flash payload, bytes, both profiles | 245148 | 245148 | 245372 |
| Static app SRAM, bytes, both profiles | 403512 | 403512 | 403512 |
| Tuner state, bytes | 2100 | 2096 | 2096 |
| CPU0 foreground / IRQ high-water, bytes | 2804 / 880 | 2804 / 880 | 2804 / 880 |
| CPU1 foreground / IRQ high-water, bytes | 120 / 256 | 120 / 256 | 120 / 256 |

In DMA8, E4 and A4 locked to partials with the baseline signals. The candidate first reported the expected pitch at 80.7 and 50.7 ms after the change respectively. B0 acquired at 70.7 ms instead of 110.7 ms. Stable updates came every 40–44 ms on the guitar notes in this capture and every 64 ms on B0, compared with 58–60 ms and 87 ms respectively.

The final linker fix did not add code or memory. Timing on physical pedals and tests with instrument DI recordings are still outstanding.

Legacy and Modern candidate packages passed container, protected-partition and manifest digest checks. The installer update keeps the version metadata at `0.5.0-alpha`. The focused OTA rehearsal accepted the correct hardware package over the previous build with the same version and rejected cross-profile packages before writing Flash.
