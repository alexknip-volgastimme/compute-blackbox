# OCTAVER v2

Play single notes. Use BASS for extended low strings down to A0 (27.5 Hz).
DRY passes the input immediately. The octave voices fade in when the tracker
has a period and follow the input envelope. Leave headroom when adding voices.

| Page | Controls in order | Defaults |
| --- | --- | --- |
| 1 | DRY, SUB -1, SUB -2, UP +1, TONE | −3.1 dB, 0 dB, off, off, 40 |
| 2 | RANGE, SHAPE, VOLUME | GUITAR, 55, 0 dB |

All five level controls run from mute to +6 dB. VOLUME acts on the sum.
TONE opens the wet low-pass filters. SHAPE blends the two sine suboctaves
into saturated, asymmetric switched waveforms inspired by the Boss OC-2.
The switches follow tracked phase to avoid false toggles on bright attacks.
UP +1 is a separate sine voice.

The [v1 archive](../../archive/llfx/octaver/) has the same ID 0x45420200.
The first five byte offsets, 0–100 values and defaults remain valid. SUB -1
and SUB -2 have unity at 50. DRY and UP +1 have unity at 100 and six new
1 dB steps above it. VOLUME follows DRY. Missing page 2 values take the
defaults above. Old presets recall their positions. The new synthesis and
filters can change perceived loudness and timbre.

## Tracking

The 48 kHz mono detector decimates to 12 kHz in GUITAR and 6 kHz in BASS.
Hysteretic rising crossings give fractional period candidates. A packed
sign comparison (BACF) rejects poor matches. Surviving lags get a 16-point
level-normalized difference test adapted from [YIN](polyharm/yin.h) and an
energy mismatch penalty. Each 2.5 ms hop checks up to eight lags, at most
one per analysis sample. Large jumps require repeated agreement. A continuous
phase accumulator follows the measured period without note quantization.
The 12 kHz synthesizer skips muted voices and interpolates back to 48 kHz.
With all wet voices off the tracker sleeps. No FFT or CPU1 worker is needed.

See the [source credits and licenses](../../web/modules/pedal-effects-v1/OCTAVER-LICENSE.txt)
for Cycfi Q, LEAF and Understudy. The divider models the switching and gain
asymmetry only. The detector and filters are specific to COMPUTE.

## Reproduction and limits

With the JieLi toolchain, ffmpeg and a [Cycfi Q checkout](https://github.com/cycfi/q/tree/b813c798bd0c12e02c7b8f0abe4944fb17cb8458)
in ../q, run from the project root. Omit the optional DI argument for synthetic tests only.

```sh
make build/modules/pedal-effects/octaver.llfx
python3 tests/octaver.py build/modules/pedal-effects/octaver.llfx --di ../q/test/audio_files
```

On the 24 named open, 12th and 24th fret plucks used during development,
the host tracker gave the following results within 500 ms of crossing 2%
full scale. Correct means within 60 cents. Octave errors count voiced
estimates within 100 cents of a one-octave mistake.

| Detector | Correct first estimate | Median to correct estimate | Octave errors |
| --- | ---: | ---: | ---: |
| Crossing search with sign score alone | 16/24 | 37.6 ms | 0.81% |
| Local polyharm YIN | 15/24 | 34.9 ms | 0% |
| OCTAVER hybrid | 24/24 | 40.1 ms | 0% |

The hybrid ranged from 8.3 to 181.3 ms, slowest on the F♯1 attack. On the
translated pi32v2 package, median SUB -1 onset was 40.1 ms and the largest
sustained pitch deviation was 18.6 cents. These measurements cover a small
development set. Fretless slides, vibrato, legato and five-string lows were
tested with synthesized signals. On four additional Q recordings (Bend-Slide G,
Hammer-Pull High E, Slide G and Slide Low E), the host tracked 97.9–99.6%
of active audio with no jumps above ten semitones between adjacent voiced
estimates. Activity used 10 ms windows with peaks above 1% full scale.
Those performances have no frame-by-frame pitch labels.

Strict COMPUMULATOR, 0.7.4 Legacy, 360 MHz, DMA8, 48 kHz, 2,452 bytes of
state. On 19,000 frames of Q low E2, CPU0 IRQ was 3.413% empty, 6.424%
at defaults and 6.698% with SUB -2 at 35 and UP +1 at 65. The latter adds
3.285 percentage points. No late blocks or DMA gaps occurred. Minimum
slack across the runs was 147 µs. A five-field v1 P4 preset and its
eight-field equivalent rendered identically through v2.

In separate strict runs, isolated SUB -1 tracked five DI plucks and two
synthetic plucks with a dominant second harmonic without a sustained octave
error. After subtracting the 16-frame transport baseline, onset on B0 took
55.2 ms and A0 took 59.9 ms. Hardware timing and listening remain unverified.
