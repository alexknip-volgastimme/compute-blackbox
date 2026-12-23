# NIETZSCHE DLY

An original four-head delay for the DLY slot. TIME sets the fourth head's delay. The other heads read the same mono recording at 25%, 50% and 75% of TIME. Dry retains the stereo input and adds zero frames to the signal path.

| Panel | Controls | Factory settings |
| --- | --- | --- |
| Main | TIME, HEADS, FEEDBACK, WET, DRY, WIDTH | 310 ms, 3+4, 38%, −10 dB, 0 dB, 75% |
| MODULATION | MOD RATE, MOD DEPTH, MOD SHAPE, LOW CUT, HIGH CUT | 0.35 Hz, 12%, SMOOTH RAND, 120 Hz, 6500 Hz |
| HEAD LEVELS | HEAD 1–4, FB MODE | All 0 dB, LAST |
| SETUP | SYNC, TAILS | OFF, ON |

The pedal scrolls each group through its standard four visible rows. The editor shows the three groups inline.

The TIME slider covers 0.5–1200 ms in 251 positions. It steps by 0.1 ms through 5 ms, 0.5 ms through 20 ms, 1 ms through 50 ms, 5 ms through 200 ms, and 10 ms through 1200 ms with 5 ms steps from 700 to 850 ms. The SETUP SYNC control uses the Master Clock's straight, triplet and dotted divisions and caps the result at 1200 ms. TIME and tempo edits glide the read heads. The Factory Default micro preset stores the complete snapshot.

HEADS selects any of the fifteen combinations. Each head also has an OFF setting and a fader from −36 to +6 dB. The stereo sum scales by the inverse square root of the number of audible heads. At full WIDTH, equal-power pans are L100, R60, L60 and R100. At zero WIDTH the four heads are centered. WET sets the repeat level and DRY sets the direct signal level. Both offer mute and −60 to +6 dB.

LAST uses head 4 before its fader and the HEADS mask. SUM uses the enabled head gains and divides their sum by the combined gain when it exceeds unity. This bounds the coherent sum at unity and preserves below-unity individual gain. Output and pan gains sit after the feedback tap. The asymmetric clipper limits the amplified feedback return at +1.0 and −0.65. A DC blocker follows it. During bypass, settings of 100% and above ramp to 55% feedback and the ordinary TAILS window lets the echoes decay. Active self-oscillation can continue with silent input.

A single shared LFO sweeps the heads in proportion to their positions. The fourth head reaches ±10 ms at full depth on long settings. Short positions cap the sweep to protect causal reads. SMOOTH RAND interpolates between successive random endpoints with a cubic curve and zero slope at each endpoint. Both cuts filter the recording before the first repeat and again on every round trip.

## Implementation and verification

The 48 kHz stereo port uses a 24 kHz mono wet path. A polyphase input halfband decimates the wet input. A polyphase FIR reconstructs the stereo wet output. The 19,712-word PCM16 ring uses 128-tick pages at 24 kHz through 800 ms and at 12 kHz above 800 ms. The return to 24 kHz waits four short pages for hysteresis. Both rates share the write position and page directory. Each page keeps its own sampling rate and remains readable until it is overwritten.

The storage halfband writes samples at their logical timestamps. A 32-tick crossfade aligns the raw and filtered paths to the FIR center, and up to eight pending full-rate samples are written when the transition finishes. The 12 kHz reads use cubic fractional interpolation within each page and interpolate linearly across rate boundaries. PCM16 nominal unity is 2048 counts, leaving headroom for the graph signal plus clipped feedback. The package uses synchronous ABI 1.4 and marks the active render through the existing RAW INPUT port. It processes the chain input and uses RAW INPUT presence to distinguish active silence from detached spillover.

Version 2 retains the module ID, control layout, factory snapshot, ABI and sample arithmetic. All four HEAD controls share one label table. Once the ring holds enough 24 kHz history, four fixed mask tests select direct reads. The 12 kHz and mixed-rate paths still use the original interpolation. TIME and clock changes can retarget the glide without rebuilding the head gains or filter coefficients. Level and filter smoothing stop independently as their targets settle.

Run the host and package probe with `python3 tests/nietzsche_dly.py build/modules/pedal-effects/nietzsche-dly.llfx`. For the strict matrix, supply a Legacy firmware package with matching ELF, the LLFX and an output directory to `tests/nietzsche_dly_strict.py`. The matrix measures the factory setup, DDLY and the empty graph on the same input. It exercises short times, live TIME and SYNC changes, the storage-rate transition, 1200 ms, both feedback modes at 95–150%, tails and the PLATFORM, NAM and SCHWARZLOCH chains.

Use `--reference` with a package that shares the current control layout to compare the two PI32 entries in the interpreter with identical DMA8 inputs and control changes. Single-effect captures align the free-running LFO after 52,800 warmup frames. Full-graph startup lengths can vary with package size, and foreground USB delivery can move a live edit by several DMA blocks. The matrix checks that every TIME and SYNC edit takes effect within 2 ms.

### Strict COMPUMULATOR at 360 MHz, DMA8

Legacy 0.7.7-memory built from the source at `d96e6bd7e82b`. CPU0 is the proportion of capture time in the audio IRQ. Peak and minimum slack are measured independently. DDLY v6 uses TIME 310 ms, FEEDBACK 38%, MIX 32%, LO CUT 120 Hz and HI CUT 6500 Hz with its default modulation and spread. NAM uses the catalog A2-Lite reference capture and Atlanta CAB IR in Short mode.

| Case | CPU0 IRQ | Peak IRQ | Minimum slack |
| --- | ---: | ---: | ---: |
| Empty | 3.39% | 8.22 μs | 158.43 μs |
| DDLY v6 | 6.86% | 15.20 μs | 151.41 μs |
| NIETZSCHE factory | 8.23% | 18.80 μs | 147.20 μs |
| Four heads, 1200 ms, maximum modulation | 11.29% | 35.12 μs | 131.44 μs |
| Short TIME edits, 0.5–20 ms | 9.31% | 24.28 μs | 142.37 μs |
| Storage crossing, live TIME and SYNC | 10.45% | 43.44 μs | 122.88 μs |
| Bypass, feedback 150%, tails on | 8.17% | 36.97 μs | 108.25 μs |
| Bypass, feedback 150%, tails off | 4.00% | 33.45 μs | 133.21 μs |
| PLATFORM → CABINET → NIETZSCHE | 17.91% | 32.64 μs | 134.02 μs |
| NAM → CAB IR Short → NIETZSCHE | 52.05% | 95.06 μs | 71.60 μs |
| NAM → CAB IR Short → NIETZSCHE → SCHWARZLOCH | 57.60% | 105.14 μs | 61.52 μs |

All 17 scenarios remained at DMA8 with zero late, masked or overwritten blocks and zero DMA gap frames. In the bypass scenario, the self-oscillating loop remained active until bypass, the spillover stayed audible after the switch, and input silence cleared the tail before reactivation. With TAILS OFF, bypass stopped wet audio and reactivation started with clean history.

| Resources | NIETZSCHE v1 | NIETZSCHE v2 | DDLY v6 |
| --- | ---: | ---: | ---: |
| LLFX bytes | 14,800 | 13,592 | 8,510 |
| Private bytes | 40,504 | 40,496 | 83,108 |
| IRQ duty above empty graph | 5.23 pp | 4.84 pp | 3.47 pp |

At matched warmup, factory and maximum-delay renders were bit-identical to v1. The PI32 comparison also matched all 301,056 stereo frames with sample-aligned changes. Live USB and chain captures differed in PCM because edit delivery or startup timing differed. These tests check operation and timing separately. Compared with v1, CPU0 IRQ duty fell from 13.11% to 9.31% during short TIME edits and from 12.85% to 10.45% during storage and SYNC changes. The SCHWARZLOCH chain peak went from 104.71 μs to 105.14 μs.

A byte-identical rebuild of the published Legacy 0.7.6 with symbols measured 8.11% for factory and 3.44% for empty. Both NAM chains and both bypass cases passed there too. The minimum slack among these six runs was 53.28 μs in the NAM chain with Short IR. These measurements are from COMPUMULATOR. Pedal timing and listening remain unverified.
