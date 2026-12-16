# Master EQ and 3 BAND EQ, COMPUTE 0.5.0-mastereq

Build `f69b51674594` uses the existing 48 kHz RBJ state-variable filter realization. Master EQ runs on CPU0 after the physical output mix and before Master gain. It takes its prepared target at a block boundary and crossfades over 256 frames without adding a delay line. The foreground DMA plan reserves time for two fully active stereo cascades. Global saves use the existing muted NOR write and resume.

## COMPUMULATOR strict

48 kHz, MINIMAL, AUTO at 396 MHz, factory NAM and Atlanta CAB IR Short. The source repeats the NAM fixture in both channels with offset and attenuation on the right. On the candidate, the panel runs OFF → 1 → 2 → 3 → OFF twice, then edits MID FREQ and MID Q on slot 1. Each slot has three nonzero bands. The LLFX row also applies active LOW, MID, HIGH and GAIN before NAM. Peaks and slack are modeled ALNK measurements.

| Build and chain | DMA in frames | Peak IRQ, µs | Min slack, µs | New DMA faults | NAM misses |
| --- | ---: | ---: | ---: | ---: | ---: |
| `5e75578` Legacy, NAM → CAB Short | 8 | 103.04 | 63.61 | 0 | 0 |
| Legacy, NAM → CAB Short + Master EQ | 8 | 112.29 | 53.99 | 0 | 0 |
| Modern, NAM → CAB Short + Master EQ | 8 | 112.29 | 53.99 | 0 | 0 |
| Legacy, 3 BAND EQ → NAM → CAB Short + Master EQ | 8 | 124.55 | 42.11 | 0 | 0 |
| Modern, 3 BAND EQ → NAM → CAB Short + Master EQ | 8 | 124.55 | 42.10 | 0 | 0 |

The empty-chain converter test compares OFF and a flat slot bit for bit at the same Master setting. A hot stereo input verifies low-shelf gain before Master and final PCM24 limiting at unity. The NOR test starts from the legacy Global word, changes each slot through panel controls, saves, and reboots with slot 3 selected. A second save and reboot retain OFF and all three slots.

## Host and packaged DSP

- Maximum error against double-precision RBJ curves was 0.001 dB across shelf boosts and cuts, 80/800/6000 Hz mid centers and Q values 0.4/0.7/10.
- 3 BAND EQ v1 (`0x45513342`) uses 280 bytes per instance. The tests cover independent histories, ±12 dB trim, trim smoothing, extended headroom and exact flat output. The strict unity render of the nominal fixture also matched PCM sample for sample.
- The Legacy application increased by 4,772 bytes. The two FWSC packages are 303,713 and 303,715 bytes. The installer update and catalog checks verify both profile identities, package integrity and the LLFX hash.
- Listening to the transitions and measuring real pedal deadline margin remain physical checks.

Run `make equalizers-test` and `python3 tests/master_eq_compumulator.py FWSC LLFX OUTPUT` with the matching ELF beside the FWSC. With the Legacy profile, add `--baseline FFT7_FWSC` to capture a comparison with the previous build.
