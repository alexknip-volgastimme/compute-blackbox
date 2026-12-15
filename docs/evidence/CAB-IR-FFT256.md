# CAB IR hardware FFT256 in COMPUTE 0.5.0-alpha-fft3

The baseline is `a6d2966` with CAB IR v7. The candidate is `fdb6710a538c` with CAB IR v8. The comparison used the Legacy guest in COMPUMULATOR Strict DMA8 at 48 kHz and 360 MHz. Each run used the same deterministic input and full-length 8,192-tap user LLIR in slot 6. The switch case selected the empty slot 7, returned to slot 6, bypassed through a scene change and enabled the original scene again.

| Metric | SHORT before → after | LONG before → after |
| --- | ---: | ---: |
| CPU0 audio IRQ time (%) | 18.91 → 18.89 | 19.39 → 19.41 |
| CPU1 outside dispatcher (%) | 0.00 → 0.00 | 35.35 → 27.12 |
| Active CAB DSPPOOL leases (bytes) | 48,876 → 48,876 | 81,384 → 80,360 |
| Peak IRQ (µs) | 42.29 → 42.29 | 42.80 → 44.24 |
| Minimum DMA slack (µs) | 124.37 → 124.38 | 122.23 → 122.43 |
| Measured impulse latency (frames) | 16 → 16 | 16 → 16 |
| DMA faults | 0 → 0 | 0 → 0 |

DSPPOOL sums the head state, shared LIR and buffer lease, and the Long state when active. The Long state shrank from 32,508 to 31,484 bytes by reusing the pending return. The shared hardware work area costs 1,032 bytes of fixed SRAM outside DSPPOOL. The combined static BSS increase is 1,056 bytes with alignment. The new package grows from 4,848 to 5,364 bytes in the separate executable allocation.

The peak difference between the two captures was one PCM24 count on this input in both modes. The host oracle also exercised the stock set, full scale, sample 8191 of the longest IR, state resets and Delay co-scheduling. The head entry is unchanged. The switch and bypass run had zero late, missed or overwritten blocks and peaked at 46.83 µs, up from 42.80 µs. Firmware XIP placement affects peak timing. Alternating placements were measured on the same input and the selected one had the lowest steady Long IRQ peak among the tested candidates.

With the hardware transform disabled locally in v8, Long used 31.01% of CPU1 outside the dispatcher. The integer spectral MAC and hardware FFT each contributed to the reduction. The earlier Vector Core reference required 50.17 µs to prepare a 256-point complex MAC and 3.38 µs to execute it. CAB IR would need per-partition scaling and repacking from different block scales. The CAB version uses a scalar integer MAC for those packed spectra. The short head stays in software, including the direct first 32 taps.

A separate Strict DMA8 run had SPEKTRALMASCHINE before CAB IR Long with both enabled. The async FFT2048 actually started and the shared worker delivered both effects with zero DMA faults, overruns or missed split or wet blocks. If a wet transform occupies the engine, CAB processes that phase in software. A bounded CPU1 timeout leaves the hardware scratch reserved and takes the software path. The fault test covers a combined start and finish callback and verifies that fallback leaves the reserved scratch untouched.

The table describes emulation. Physical timing and listening acceptance remain open.
