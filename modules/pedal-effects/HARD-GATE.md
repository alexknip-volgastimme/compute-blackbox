# HARD GATE v1

[Install the LLFX](../../web/modules/pedal-effects-v1/HARD-GATE.llfx) from **Comp** on the FX button. The module uses the standard COMPUTE SETUP. Try Drive → Amp → HARD GATE → Cab → Delay → Reverb to cut amp noise while leaving repeats and room tails intact. Start with Smart Gate off.

* **SENS 50** opens at −45 dBFS peak (about 9.1 mV peak on the [Black Box scale](../../sdk/llfx/GAIN-STAGING.md)). Increase it if idle noise keeps the gate open. Positions 0, 25, 50, 75 and 100 correspond to −80, −57.5, −45, −32.5 and −15 dBFS. The central 50 steps span 0.5 dB each.
* **DECAY 15** gives a tight stop. The cubic time curve gives finer control at short settings. The knob changes the speed of an ongoing fade.

The larger absolute RAW INPUT channel opens the gate on the crossing sample. Both graph channels follow the same smoothstep gain. Reattacks reverse the ramp immediately. Fully open frames pass unchanged, including guard bits. Closed frames are exact zeros. The effect adds no lookahead, audio buffer or algorithmic latency.

The detector tracks the peak of each eight-frame window. Peaks above 45% of the opening threshold sustain the note. A drop in one window from the opening threshold to below 36% starts a 2 ms timer. A shallower drop from the sustain band takes 8 ms. A rebound cancels this shortcut. Continuous levels below 10% time out after 10 ms and the general hold expires after 16 ms. This bridges long cancellations between the fundamental and second harmonic on low strings. Input noise that reaches the sustain band can hold an already open gate. A detached spillover callback with no RAW port leaves upstream tails unchanged.

## Measurements at 48 kHz

Host step tests with the same right-channel RAW and constant stereo probe for both gates. Smart Gate used manual −45 dBFS with AUTO attack and release. Entries count the first affected sample in the ramp duration.

| Gate | RAW peak counts | First sample gain, dB | To −1 dB, ms | Stop decision, ms | Stop to −60 dB, ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| HARD GATE 50/15 | 48,000 | −34.12 | 0.208 | 2.00 | 7.85 |
| HARD GATE 50/15 | 800,000 | −22.61 | 0.104 | 2.00 | 7.85 |
| Smart Gate | 48,000 | −39.66 | 4.438 | 25.48 | 360.08 |
| Smart Gate | 800,000 | −18.06 | 0.354 | 54.77 | 389.38 |

At DECAY 0, 15, 30, 50, 75 and 100 the fade alone reached −60 dB in 1.00, 5.85, 13.33, 31.17, 73.42 and 147.27 ms. The abrupt step test ended on a detector boundary. Phase can add up to seven samples. The synthetic 3 ms palm mute followed by noise and hum took 13.69 ms from the end of damping to −60 dB. Changing the approach to the same residual level gave 2, 8 and 16 ms decisions. No periodic closures occurred on the near-threshold sine and second-harmonic tests from B0 through E2. Both gates stayed open on the continuous [Guitar-TECHS Low riff DI](../../docs/DSP-PROFILE.md) resampled to 48 kHz. Listening on the physical pedal remains open.

## COMPUMULATOR strict

Legacy 0.8.3-fix from 6ee82ec51a2f, 360 MHz, 1.5 s warmup, 7,680 frames per case. All chains ran at DMA8 in FIXED8 and MINIMAL. The columns give total CPU0 IRQ duty for each input, the highest IRQ and the least slack across the three inputs. CAB IR used Atlanta Short. The full chain used RED LLAMA v2, JVM AMP, HARD GATE, CAB IR, DDLY and ROOM.

| Chain | Policy | Open % | Closed % | Switching % | Peak µs | Slack µs |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Empty | FIXED8 | 3.38 | 3.38 | 3.38 | 5.64 | 161.00 |
| Empty | MINIMAL | 3.39 | 3.39 | 3.39 | 5.66 | 160.98 |
| HARD GATE | FIXED8 | 5.29 | 4.98 | 5.19 | 9.31 | 157.34 |
| HARD GATE | MINIMAL | 5.30 | 4.99 | 5.20 | 9.33 | 157.31 |
| JVM → gate → CAB | FIXED8 | 31.09 | 30.76 | 30.98 | 64.01 | 102.64 |
| JVM → gate → CAB | MINIMAL | 31.10 | 30.77 | 30.99 | 64.03 | 102.64 |
| RECTO → gate → CAB | FIXED8 | 31.03 | 30.69 | 30.92 | 63.31 | 103.35 |
| RECTO → gate → CAB | MINIMAL | 31.05 | 30.70 | 30.93 | 63.39 | 103.27 |
| NAM A2-Lite → gate → CAB | FIXED8 | 52.72 | 52.40 | 52.61 | 95.93 | 70.73 |
| NAM A2-Lite → gate → CAB | MINIMAL | 56.00 | 55.68 | 55.89 | 105.01 | 61.65 |
| Full | FIXED8 | 42.84 | 42.24 | 42.48 | 81.47 | 85.19 |
| Full | MINIMAL | 42.88 | 42.27 | 42.51 | 83.98 | 82.22 |

The gate added 1.60–1.91 percentage points over the empty chain. All 36 captures plus the room-tail scene test ran without late, overwritten or masked blocks, DMA gaps or new worker misses. Standalone strict PCM matched the host exactly after the empty-chain 16-frame transport and Master gain. The package entry also matched host PCM at 8 and 16 frames with separate RAW and graph signals, including the DI.

The 986-byte resident package contains 790 bytes of PI32 code. Each instance needs 48 bytes of state and no CPU1 worker. LIB5 uses 992 aligned payload bytes and one existing 20-byte directory slot. The COMPUTE catalog storage test used 127 sectors both before and after the addition. Free space and placement on a particular pedal can differ.

### Reproduce

Run from the repository root with the [engineering tools](../../docs/ENGINEERING.md). Optionally append a 48 kHz DI WAV to the host command. Use a fresh directory for each strict run.

```sh
make build/modules/pedal-effects/hard-gate.llfx
python3 tests/hard_gate.py build/modules/pedal-effects/hard-gate.llfx
sh tools/build.sh m12-unified
python3 tests/hard_gate_strict.py build/m12-unified/*-Legacy-BlackBox.fwsc build/hard-gate-strict
```
