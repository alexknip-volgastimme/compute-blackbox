# Black Box Legacy · Analog input to output at 48 kHz

Measured 2026-12-30 on one physical Black Box Legacy with an empty graph.
At DMA8, the peak of the analog return arrived **38 samples (0.792 ms)**
after the direct reference on both 0.9.7 and the DMA stabilization candidate.
The observed difference was zero samples on all ten pairs.

| Firmware build | DMA frames | Peak offset, samples | Peak, ms | Correlation, ms |
| --- | ---: | ---: | ---: | ---: |
| 0.9.7 · `f58d71c80fea` | 8 | 38 | 0.792 | 0.807 |
| Candidate · `8a3bd75733f5` | 8 | 38 | 0.792 | 0.806 |
| Candidate · `8a3bd75733f5` | 16 | 54 | 1.125 | 1.139 |
| Candidate · `8a3bd75733f5` | 32 | 86 | 1.792 | 1.804 |
| Candidate · `8a3bd75733f5` | 64 | 150 | 3.125 | 3.135 |
| Candidate · `8a3bd75733f5` | 128¹ | 278 | 5.792 | 5.794 |

Each row covers one take with ten pulses. Within each take all ten peak offsets
were identical, so the median, P95, minimum and maximum coincide.
The five candidate measurements fit `peak_samples = 22 + 2 × DMA_frames`.
Divide by 48 for milliseconds at this sample rate. The intercept is empirical.
The measured change from DMA16 to DMA64 was **+2.000 ms**.

## How to repeat the comparison

1. Use a 6 s, 48 kHz, 24-bit stimulus with a single positive sample at
   −18 dBFS (PCM value 1056063) at frame 48000 and every 24000 frames
   thereafter, ten pulses in total. Both source channels are identical.
   Disable tempo following. Confirm 24000 frames between recorded peaks.
2. In Studio One, record the direct analog path from RME Fireface UCX output 5
   to input 3. Insert the pedal in that path and record the same passage on the
   same timeline. Keep sample rate, buffer, record offset and project routing
   fixed. Preserve the time origin when exporting the mono returns.
3. For each pulse, subtract the direct absolute peak index from the pedal
   absolute peak index. The first direct peak was at zero-based frame 288001.
   The first candidate peaks were 288039, 288055, 288087, 288151 and 288279.
   Each following peak was exactly 24000 frames later.
4. For a second estimate, center a 256-sample window on each respective peak
   (128 samples before it). Remove each window's mean. Cross-correlate the
   return against the reference and fit a parabola through the largest
   absolute correlation peak and its two neighbors. Add the fractional lag
   to the peak-index difference. The last column gives the mean over ten pulses.

## Scope

The operator identified the builds and DMA settings. The 0.9.7 reference used
MINIMAL with actual DMA8. ¹ The last file was labeled `1228.wav` and interpreted
as DMA128. Its 278-sample offset matches the trend. The WAV contains no device
telemetry. An earlier time-stretched pair was excluded.

These are sequential recordings using a common direct reference. Level settings
may have changed between firmware runs. This comparison covers steady-state
timing only. It leaves absolute gain, jitter across restarts, audio continuity
during DMA changes, loaded graphs and Modern hardware untested. See the
[bench procedure](../BENCH.md) for wider hardware qualification.
