# MULTIGATE v1

[Install MULTIGATE.llfx](../../web/modules/pedal-effects-v1/MULTIGATE.llfx) from **Comp** on the FX button. Start with Guitar → MULTIGATE → Drive → Amp → Cab. MULTIGATE averages the two channels in PCM counts and sends the same result to both outputs. Place it before any processing whose stereo image you want to keep. The ordinary system SETUP is available.

- **SENS 50** uses a −45 dBFS peak reference, about 9.1 mV peak on the [Black Box input scale](../../sdk/llfx/GAIN-STAGING.md). Positions 0, 25, 50, 75 and 100 set the reference to −80, −57.5, −45, −32.5 and −15 dBFS. Opening levels for LOW, MID and HIGH are 90%, 72% and 44% of the reference respectively. Closing levels are 56% of the corresponding opening levels.
- **DECAY 15** gives a MID fade of about 5.85 ms to −60 dB after the release decision. A cubic control curve sets the base time. LOW fades at 0.7× and HIGH at 0.5× that time. The DSP applies smoothstep gain endpoints with sample interpolation, and reverses the fade from the current gain when a band reopens.

## Crossover and detector

Two first-order IIR low-passes have −3 dB corners at 200 Hz and 1600 Hz. LOW is the lower low-pass, MID the difference between the two low-passes, and HIGH the input minus the upper low-pass. Their complex responses sum to unity. This preserves the mono PCM word exactly at three unity gains, and produces digital zero when all three bands close. Equal-level crossings between adjacent bands are 231 Hz and 1539 Hz. The broad overlap and 6 dB/octave asymptotic skirts are audible with soloed bands. With MID muted and the others open, the deepest measured response is −13.0 dB around 592 Hz. At half MID gain the depth is −4.27 dB. All 27 combinations of 0, 0.5 and 1 gain were checked at seven frequencies with no boost above unity.

The sound and RAW INPUT use the same split. A shared history serves both while their mono samples match. On the first mismatch two histories continue from the same existing filter state. A slot change, Smart Gate, or other upstream module can change that audio stream without affecting the key. Both filters keep running at the endpoints. This requires no lookahead or audio buffer.

Low, middle and high peaks are tracked over eight-sample windows. A strong pick can open all three gains on the crossing sample using the HIGH split and RAW level. The same peak measurements can also open the three gains on a window boundary when two bands have strong energy. A shared opening gives each band at least 2 ms of hold. Each band then uses its own hysteresis and hold of up to 20, 18 and 9 ms. A fast fall in RAW level shortens the holds to about 2.67 ms and inhibits reopening from filter ringdown until RAW returns. The long end of the hold bridges low-note valleys. A gradual fade or noise in the hysteresis band can delay the release decision.

The synchronous two-control package uses host port profile 2. The SDK delivers the firmware attack event through the native control profile and a RETRIG subscriber. MULTIGATE gets its pick cue from its existing RAW band detectors.

## Host measurements at 48 kHz

A strong step opened on the same sample, with first-sample gain −18.06 dB and a typical rise to −1 dB in 0.167–0.229 ms depending on where the step landed in the detector window. A weak band crossing waits for the next window boundary. The release time below starts after the detector decision. Add 2.67 ms for the aligned hard-stop fixture. The remaining endpoint rounds to digital zero.

| DECAY | LOW to −60 dB, ms | MID to −60 dB, ms | HIGH to −60 dB, ms |
| ---: | ---: | ---: | ---: |
| 0 | 0.81 | 1.00 | 0.50 |
| 15 | 4.15 | 5.85 | 2.98 |
| 30 | 9.33 | 13.33 | 6.67 |
| 50 | 21.83 | 31.19 | 15.60 |
| 75 | 51.40 | 73.42 | 36.71 |
| 100 | 103.08 | 147.25 | 73.63 |

The near-threshold LOW detector held unity on B0 through E2 with pure tones and second harmonics. In mixed-tone tests at SENS 50 the gate reduced 5.5 kHz interference by 28.60 dB under an 80 Hz note, 50 Hz hum by 12.42 dB under a 650 Hz note and 100 Hz hum by 24.99 dB under a 5.5 kHz note. The notes lost 0.64, 0.51 and 1.27 dB respectively. When the broad-band gate is open it passes the full mixture at unity. With a quiet key, a loud independent effect input stays muted. Abrupt stops at a waveform peak were checked for false reopening in other bands.

The package entry matched host PCM at block lengths 8 and 16 with shared and independent inputs, including the [Guitar-TECHS Low riff DI](../../docs/DSP-PROFILE.md). The bench tests use −18 dBFS RMS as the Black Box instrument reference. Real pickups and gain staging can change the best SENS setting. Musical evaluation on the pedal remains open.

## COMPUMULATOR strict

Legacy 0.8.3-fix built from main at 4c18aa43cefa, 360 MHz, 48 kHz. The matrix uses RED LLAMA v2, JVM AMP, RECTO AMP, NAM A2-Lite, CAB IR Atlanta Short, DDLY and ROOM. Open, closed and switching inputs each run for 7,680 frames after 1.5 s of warm-up. The cold capture arms at the first available DMA boundary after startup with no extra warm-up. The table gives total CPU0 IRQ duty and the range limits from separate IRQ captures.

| Chain | Policy | Open % | Closed % | Switching % | Peak IRQ µs | Min. slack µs | Cold CPU0 % | Cold peak µs | Cold slack µs |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Empty | FIXED8 | 3.38 | 3.38 | 3.38 | 5.64 | 161.00 | 3.41 | 7.88 | 158.77 |
| Empty | MINIMAL | 3.39 | 3.39 | 3.39 | 5.66 | 160.98 | 3.42 | 7.90 | 158.75 |
| MULTIGATE | FIXED8 | 6.43 | 6.60 | 6.67 | 11.88 | 154.77 | 6.44 | 11.83 | 154.83 |
| MULTIGATE | MINIMAL | 6.44 | 6.61 | 6.68 | 11.89 | 154.76 | 6.45 | 11.85 | 154.81 |
| Gate → JVM → CAB | FIXED8 | 32.30 | 32.24 | 32.46 | 67.69 | 98.97 | 32.30 | 66.84 | 99.82 |
| Gate → JVM → CAB | MINIMAL | 32.00 | 31.94 | 32.18 | 67.67 | 98.98 | 32.03 | 67.71 | 98.56 |
| Gate → RECTO → CAB | FIXED8 | 32.18 | 32.32 | 32.43 | 62.45 | 104.22 | 32.18 | 65.17 | 101.50 |
| Gate → RECTO → CAB | MINIMAL | 32.19 | 32.33 | 32.45 | 62.47 | 104.20 | 32.19 | 65.19 | 101.48 |
| Gate → NAM → CAB | FIXED8 | 51.51 | 51.68 | 51.75 | 94.83 | 71.84 | 51.51 | 93.75 | 72.91 |
| Gate → NAM → CAB | MINIMAL | 54.80 | 54.97 | 55.04 | 104.02 | 62.63 | 58.07 | 108.59 | 58.07 |
| Gate → Drive → JVM → CAB → Delay → Room | FIXED8 | 43.97 | 43.70 | 43.96 | 84.92 | 81.56 | 43.92 | 84.60 | 81.84 |
| Gate → Drive → JVM → CAB → Delay → Room | MINIMAL | 43.98 | 43.72 | 43.97 | 84.93 | 81.73 | 43.93 | 84.62 | 82.05 |

All 59 strict runs used DMA8, with no deadline misses, masked or overwritten blocks, DMA gaps, or new worker faults during capture. The cold NAM FIXED8 admission accepted 8 frames in one attempt with zero faults and used 2,363 of 4,000 timer ticks at peak. The standalone gate added 3.05–3.29 percentage points of CPU0 IRQ duty over the empty chain. After RED LLAMA, with separate input histories, the chain added 2.63–2.87 points over RED LLAMA alone on FIXED8. Those differences include routing and instruction-cache effects. In a separate PI32 instruction count attributed by source lines, RAW access and the mono sums used about 15 instructions per frame, the shared crossover and history checks about 15, and the band detectors and gain scheduling about 50–54. The independent graph history increased the crossover count to about 27. These instruction counts estimate compiled work. IRQ duty measures modeled execution time.

The 1,888-byte LLFX image contains 1,692 bytes of PI32 text and needs 160 bytes per instance. It uses no CPU1 worker and adds zero algorithmic samples. The LIB5 payload is 1,888 bytes after alignment plus an existing 20-byte directory slot. The COMPUTE catalog storage model used 129 sectors with and without MULTIGATE. Strict standalone PCM matched the host after applying the measured 16-frame transport and Master gain. The closed gate before NAM produced the same settled PCM as feeding digital silence directly to NAM. The NAM/CAB path itself returned 141 peak counts downstream.

### Guitar DI through RECTO AMP

The test uses the same excerpt and stopped-string interference for each chain. HARD GATE uses the same SENS 50 and DECAY 15 and the same position before RECTO. RMS values are PCM counts at the DAC. The quiet window begins 1,600 frames after the DI cut.

| Chain | DI RMS | Quiet window RMS | Quiet window change |
| --- | ---: | ---: | ---: |
| RECTO AMP | 225926.54 | 76324.06 | 0 dB |
| MULTIGATE → RECTO AMP | 225926.48 | 2515.23 | −29.64 dB |
| HARD GATE → RECTO AMP | 225926.62 | 2514.16 | −29.64 dB |

Both gates preserve the sustained passage and suppress this quiet window by roughly the same amount. The separately keyed interference tests above exercise the additional filtering while the instrument is still playing.

### Reproduce

Run from the repository root with the [engineering tools](../../docs/ENGINEERING.md). Append a 48 kHz DI WAV to the host command or pass `--di` to the strict command for the amp comparison.

```sh
make build/modules/pedal-effects/multigate.llfx
python3 tests/multigate.py build/modules/pedal-effects/multigate.llfx
sh tools/build.sh m12-unified
python3 tests/multigate_strict.py build/m12-unified/*-Legacy-BlackBox.fwsc build/multigate-strict
```
