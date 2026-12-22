# NIETZSCHE DLY v1

An original four-head delay for the DLY slot. TIME sets the fourth head's delay. The other heads read the same mono recording at 25%, 50% and 75% of TIME. Dry retains the stereo input and adds zero frames to the signal path.

| Panel | Controls | Factory settings |
| --- | --- | --- |
| Main | TIME, HEADS, FEEDBACK, MIX, WIDTH | 310 ms, 3+4, 38%, 32%, 75% |
| MODULATION | MOD RATE, MOD DEPTH, MOD SHAPE, LOW CUT, HIGH CUT | 0.35 Hz, 12%, SMOOTH RAND, 120 Hz, 6500 Hz |
| HEAD LEVELS | HEAD 1–4, FB MODE | All 0 dB, LAST |
| SETUP | SYNC, TAILS | OFF, ON |

The pedal scrolls each group through its standard four visible rows. The editor shows the three groups inline.

The TIME slider covers 0.5–1200 ms in 251 positions. It steps by 0.1 ms through 5 ms, 0.5 ms through 20 ms, 1 ms through 50 ms, 5 ms through 200 ms, and 10 ms through 1200 ms with 5 ms steps from 700 to 850 ms. The SETUP SYNC control uses the Master Clock's straight, triplet and dotted divisions and caps the result at 1200 ms. TIME and tempo edits glide the read heads. The Factory Default micro preset stores the complete snapshot.

HEADS selects any of the fifteen combinations. Each head also has an OFF setting and a fader from −36 to +6 dB. The stereo sum scales by the inverse square root of the number of audible heads. At full WIDTH, equal-power pans are L100, R60, L60 and R100. At zero WIDTH the four heads are centered. MIX crossfades dry and wet.

LAST uses head 4 before its fader and the HEADS mask. SUM uses the enabled head gains and divides their sum by the combined gain when it exceeds unity. This bounds the coherent sum at unity and preserves below-unity individual gain. MIX and the pan gains stay outside the feedback path. The asymmetric clipper limits the amplified feedback return at +1.0 and −0.65. A DC blocker follows it. During bypass, settings of 100% and above ramp to 55% feedback and the ordinary TAILS window lets the echoes decay. Active self-oscillation can continue with silent input.

A single shared LFO sweeps the heads in proportion to their positions. The fourth head reaches ±10 ms at full depth on long settings. Short positions cap the sweep to protect causal reads. SMOOTH RAND interpolates between successive random endpoints with a cubic curve and zero slope at each endpoint. Both cuts filter the recording before the first repeat and again on every round trip.

## Implementation and verification

The 48 kHz stereo port uses a 24 kHz mono wet path. A polyphase input halfband decimates the wet input. A polyphase FIR reconstructs the stereo wet output. The 19,712-word PCM16 ring uses 128-tick pages at 24 kHz through 800 ms and at 12 kHz above 800 ms. The return to 24 kHz waits four short pages for hysteresis. Both rates share the write position and page directory. Each page keeps its own sampling rate and remains readable until it is overwritten.

The storage halfband writes samples at their logical timestamps. A 32-tick crossfade aligns the raw and filtered paths to the FIR center, and up to eight pending full-rate samples are written when the transition finishes. The 12 kHz reads use cubic fractional interpolation within each page and interpolate linearly across rate boundaries. PCM16 nominal unity is 2048 counts, leaving headroom for the graph signal plus clipped feedback. The package uses synchronous ABI 1.4 and marks the active render through the existing RAW INPUT port. It processes the chain input and uses RAW INPUT presence to distinguish active silence from detached spillover.

Run the host and package probe with `python3 tests/nietzsche_dly.py build/modules/pedal-effects/nietzsche-dly.llfx`. For the strict matrix, supply a Legacy firmware package with matching ELF, the LLFX and an output directory to `tests/nietzsche_dly_strict.py`. The matrix measures the factory setup, DDLY and the empty graph on the same input. It exercises short times, live TIME and SYNC changes, the storage-rate transition, 1200 ms, both feedback modes at 95–150%, tails and the PLATFORM, NAM and SCHWARZLOCH chains.

### Strict COMPUMULATOR at 360 MHz, DMA8

Legacy 0.7.7-memory built from the source at `c98ae534679f`. CPU0 is the proportion of capture time in the audio IRQ. Peak and minimum slack are measured independently. DDLY v6 uses TIME 310 ms, FEEDBACK 38%, MIX 32%, LO CUT 120 Hz and HI CUT 6500 Hz with its default modulation and spread. NAM uses the catalog A2-Lite reference capture and Atlanta CAB IR in Short mode.

| Case | CPU0 IRQ | Peak IRQ | Minimum slack |
| --- | ---: | ---: | ---: |
| Empty | 3.39% | 8.22 μs | 158.43 μs |
| DDLY v6 | 6.86% | 15.20 μs | 151.41 μs |
| NIETZSCHE factory | 8.61% | 24.23 μs | 142.43 μs |
| Four heads, 1200 ms, maximum modulation | 11.54% | 41.55 μs | 124.25 μs |
| Short TIME edits, 0.5–20 ms | 13.10% | 35.61 μs | 131.06 μs |
| Storage crossing, live TIME and SYNC | 12.85% | 53.34 μs | 113.32 μs |
| PLATFORM → CABINET → NIETZSCHE | 18.31% | 41.52 μs | 125.15 μs |
| NAM → CAB IR Short → NIETZSCHE | 52.37% | 95.62 μs | 71.04 μs |
| NAM → CAB IR Short → NIETZSCHE → SCHWARZLOCH | 57.92% | 104.71 μs | 61.96 μs |

The matrix remained at DMA8 with zero late or overwritten blocks and zero DMA gap frames. In the bypass scenario, the self-oscillating loop remained active until bypass, the spillover stayed audible after the switch, and input silence cleared the tail before reactivation. With TAILS OFF, bypass stopped wet audio and reactivation started with clean history.

The package is 14,800 bytes with 40,504 bytes of private state. DDLY v6 is 8,510 bytes with 83,108 bytes of private state. The factory IRQ duty adds 5.22 percentage points to the empty graph in the main build. The published 0.7.6 Legacy firmware was also exercised using a byte-identical build with symbols. Its factory case took 8.44%, compared with 3.44% for its empty graph. The 0.7.6 NAM and bypass cases passed as well.
