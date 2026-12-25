# MULTIGATE v2

[Install MULTIGATE.llfx](../../web/modules/pedal-effects-v1/MULTIGATE.llfx) from **Comp** on the FX button. Start with Guitar → MULTIGATE → Drive → Amp → Cab. MULTIGATE averages the two channels in PCM counts and sends the same result to both outputs. Place it before any processing whose stereo image you want to keep. The ordinary system SETUP is available.

- **SENS 50** uses a −45 dBFS peak reference, about 9.1 mV peak on the [Black Box input scale](../../sdk/llfx/GAIN-STAGING.md). Positions 0, 25, 50, 75 and 100 set the reference to −80, −57.5, −45, −32.5 and −15 dBFS. Opening levels for LOW, MID and HIGH are 90%, 72% and 44% of the reference respectively. Closing levels are 56% of the corresponding opening levels.
- **DECAY 15** gives a MID fade of about 8.71 ms to −60 dB after the release decision. A cubic control curve sets the base time. LOW fades at 0.81× and HIGH at 0.68× that time. The DSP interpolates between gain targets every eight samples. Each target is 2t² − t⁴, where t falls linearly from 1 to 0. A new pick reverses the fade from the current gain.

Version 2 keeps the original module ID, SENS thresholds, controls and saved values. The first step on a strong pick is half as large. The bands close more gradually, especially HIGH. At DECAY 15 the steepest per-sample gain drops are 41% smaller for LOW, 31% smaller for MID and 49% smaller for HIGH than in v1. The time to detect a hard stop is unchanged. At each of the 101 DECAY positions all three bands reached −60 dB later and had a smaller maximum gain drop per sample than in v1.

## Crossover and detector

Two first-order IIR low-passes have −3 dB corners at 200 Hz and 1600 Hz. LOW is the lower low-pass, MID the difference between the two low-passes, and HIGH the input minus the upper low-pass. Their complex responses sum to unity. This preserves the mono PCM word exactly at three unity gains, and produces digital zero when all three bands close. Equal-level crossings between adjacent bands are 231 Hz and 1539 Hz. The broad overlap and 6 dB/octave asymptotic skirts are audible with soloed bands. With MID muted and the others open, the deepest measured response is −13.0 dB around 592 Hz. At half MID gain the depth is −4.27 dB. All 27 combinations of 0, 0.5 and 1 gain were checked at seven frequencies with no boost above unity.

The sound and RAW INPUT use the same split. A shared history serves both while their mono samples match. On the first mismatch two histories continue from the same existing filter state. A slot change, Smart Gate, or other upstream module can change that audio stream without affecting the key. Both filters keep running at the endpoints. This requires no lookahead or audio buffer.

Low, middle and high peaks are tracked over eight-sample windows. A strong pick can open all three gains on the crossing sample using the HIGH split and RAW level. The same peak measurements can also open the three gains on a window boundary when two bands have strong energy. A shared opening gives each band at least 2 ms of hold. Each band then uses its own hysteresis and hold of up to 20, 18 and 9 ms. A fast fall in RAW level shortens the holds to about 2.67 ms and inhibits reopening from filter ringdown until RAW returns. The long end of the hold bridges low-note valleys. A gradual fade or noise in the hysteresis band can delay the release decision.

The synchronous two-control package uses host port profile 2. The SDK delivers the firmware attack event through the native control profile and a RETRIG subscriber. MULTIGATE gets its pick cue from its existing RAW band detectors.

## Host measurements at 48 kHz

A strong step opened on the same sample, with first-sample gain −24.08 dB and a rise to −1 dB in 0.313–0.354 ms across all eight detector offsets. In v1 these measurements were −18.06 dB and 0.167–0.229 ms. A second pick during the rise preserves the current slope. A weak band crossing waits for the next window boundary. The release time below starts after the detector decision. Add 2.67 ms for the aligned hard-stop fixture. The remaining endpoint rounds to digital zero.

| DECAY | LOW to −60 dB, ms | MID to −60 dB, ms | HIGH to −60 dB, ms |
| ---: | ---: | ---: | ---: |
| 0 | 1.29 | 1.50 | 1.00 |
| 15 | 7.06 | 8.71 | 5.94 |
| 30 | 15.00 | 18.52 | 12.60 |
| 50 | 31.69 | 39.13 | 26.60 |
| 75 | 67.79 | 83.69 | 56.92 |
| 100 | 127.90 | 157.90 | 107.38 |

The near-threshold LOW detector held unity on B0 through E2 with pure tones and second harmonics. In mixed-tone tests at SENS 50 the gate reduced 5.5 kHz interference by 28.60 dB under an 80 Hz note, 50 Hz hum by 12.42 dB under a 650 Hz note and 100 Hz hum by 24.99 dB under a 5.5 kHz note. The notes lost 0.64, 0.51 and 1.27 dB respectively. When the broad-band gate is open it passes the full mixture at unity. With a quiet key, a loud independent effect input stays muted. Abrupt stops at a waveform peak were checked for false reopening in other bands.

The package entry matched host PCM at block lengths 8 and 16 with shared and independent inputs, including the [Guitar-TECHS Low riff DI](../../docs/DSP-PROFILE.md). The bench tests use −18 dBFS RMS as the Black Box instrument reference. Real pickups and gain staging can change the best SENS setting. Musical evaluation on the pedal remains open.

## COMPUMULATOR strict

Legacy 0.8.3-fix built from main at 5f0c1ca7117f, 360 MHz, 48 kHz. The matrix uses RED LLAMA v2, JVM AMP, RECTO AMP, NAM A2-Lite, CAB IR Atlanta Short, DDLY and ROOM. Open, closed and switching inputs each run for 7,680 frames after 1.5 s of warm-up. The cold capture arms at the first available DMA boundary after startup with no extra warm-up. The table gives total CPU0 IRQ duty and the range limits from separate IRQ captures.

| Chain | Policy | Open % | Closed % | Switching % | Peak IRQ µs | Min. slack µs | Cold CPU0 % | Cold peak µs | Cold slack µs |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Empty | FIXED8 | 3.38 | 3.38 | 3.38 | 5.64 | 161.00 | 3.41 | 7.88 | 158.77 |
| Empty | MINIMAL | 3.39 | 3.39 | 3.39 | 5.66 | 160.98 | 3.42 | 7.90 | 158.75 |
| MULTIGATE | FIXED8 | 6.47 | 6.54 | 6.71 | 11.94 | 154.73 | 6.47 | 11.88 | 154.79 |
| MULTIGATE | MINIMAL | 6.48 | 6.54 | 6.73 | 12.05 | 154.62 | 6.49 | 11.99 | 154.67 |
| Gate → JVM → CAB | FIXED8 | 32.33 | 32.17 | 32.51 | 62.47 | 104.19 | 32.33 | 62.89 | 103.76 |
| Gate → JVM → CAB | MINIMAL | 32.33 | 32.16 | 32.51 | 62.41 | 104.25 | 32.33 | 62.91 | 103.75 |
| Gate → RECTO → CAB | FIXED8 | 32.20 | 32.23 | 32.45 | 66.04 | 99.75 | 32.20 | 65.34 | 100.58 |
| Gate → RECTO → CAB | MINIMAL | 32.21 | 32.25 | 32.46 | 66.06 | 100.60 | 32.21 | 65.32 | 101.33 |
| Gate → NAM → CAB | FIXED8 | 51.53 | 51.60 | 51.77 | 94.55 | 72.11 | 51.54 | 93.81 | 72.86 |
| Gate → NAM → CAB | MINIMAL | 54.84 | 54.91 | 55.08 | 103.84 | 62.81 | 58.10 | 108.65 | 58.02 |
| Gate → Drive → JVM → CAB → Delay → Room | FIXED8 | 44.03 | 43.65 | 44.00 | 86.66 | 79.55 | 43.96 | 85.91 | 80.35 |
| Gate → Drive → JVM → CAB → Delay → Room | MINIMAL | 44.03 | 43.66 | 44.01 | 86.68 | 79.69 | 43.98 | 85.93 | 80.37 |

All 59 strict runs used DMA8, with no deadline misses, masked or overwritten blocks, DMA gaps, or new worker faults during capture. The cold NAM FIXED8 admission accepted 8 frames in one attempt with zero faults and used 2,365 of 4,000 timer ticks at peak. The standalone gate added 3.08–3.33 percentage points of CPU0 IRQ duty over the empty chain. After RED LLAMA, with separate input histories, the chain added 2.67–2.90 points over RED LLAMA alone on FIXED8. Those differences include routing and instruction-cache effects. In a separate PI32 instruction count attributed by source lines, RAW access and the mono sums used about 16 instructions per frame, the shared crossover and history checks about 17, and the band detectors and gain scheduling about 48–49. The independent graph history increased the crossover count to about 29. These instruction counts estimate compiled work. IRQ duty measures modeled execution time.

The 1,896-byte LLFX image contains 1,700 bytes of PI32 text and needs 160 bytes per instance. It uses no CPU1 worker and adds zero algorithmic samples. The LIB5 payload is 1,904 bytes after alignment plus an existing 20-byte directory slot. The COMPUTE catalog storage model used 129 sectors with either version of MULTIGATE. Strict standalone PCM matched the host after applying the measured 16-frame transport and Master gain. The closed gate before NAM produced the same settled PCM as feeding digital silence directly to NAM. The NAM/CAB path itself returned 141 peak counts downstream.

### Comparison with v1

The paired strict capture used the same Legacy firmware and FIXED8 with a 1,500,000-count impulse at frame 64 followed by the stopped-string DI fixture at frame 1,024. The first impulse output fell from 46,875 to 23,437 counts. Both paths had 16 frames of transport latency. The first 16 DI frames lost 2.13 dB RMS relative to v1. The sustained window (frames 800–7,999 relative to the DI onset) was bit-identical. Both versions reached digital silence during the quiet window. CPU0 IRQ duty went from 6.500% to 6.505%.

### Guitar DI through RECTO AMP

The test uses the same excerpt and stopped-string interference for each chain. HARD GATE uses the same SENS 50 and DECAY 15 and the same position before RECTO. RMS values are PCM counts at the DAC. The quiet window begins 1,600 frames after the DI cut.

| Chain | DI RMS | Quiet window RMS | Quiet window change |
| --- | ---: | ---: | ---: |
| RECTO AMP | 225926.54 | 76324.06 | 0 dB |
| MULTIGATE → RECTO AMP | 225926.20 | 2512.62 | −29.65 dB |
| HARD GATE → RECTO AMP | 225926.62 | 2514.16 | −29.65 dB |

Both gates preserve the sustained passage and suppress this quiet window by roughly the same amount. The separately keyed interference tests above exercise the additional filtering while the instrument is still playing.

### Reproduce

Run from the repository root with the [engineering tools](../../docs/ENGINEERING.md). Append a 48 kHz DI WAV to the host command or pass `--di` to the strict command for the amp comparison.

```sh
make build/modules/pedal-effects/multigate.llfx
python3 tests/multigate.py build/modules/pedal-effects/multigate.llfx
sh tools/build.sh m12-unified
python3 tests/multigate_strict.py build/m12-unified/*-Legacy-BlackBox.fwsc build/multigate-strict
```
