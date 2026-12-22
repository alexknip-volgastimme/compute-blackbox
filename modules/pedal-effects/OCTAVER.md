# OCTAVER v4

Play single notes. GUITAR covers standard four-string bass down to E1
(41.2 Hz). Use BASS for five strings including B0 (30.87 Hz) and Drop A
(27.5 Hz). Mute the previous string when crossing strings.
DRY passes the input immediately. The octave voices fade in when the tracker
has a period and follow the input envelope. Leave headroom when adding voices.

| Page | Controls in order | Defaults |
| --- | --- | --- |
| 1 | DRY, SUB -1, SUB -2, UP +1, TONE | 50, 50, 0, 0, 40 |
| 2 | RANGE, SHAPE, VOLUME | GUITAR, 55, 50 |

All five level controls use linear gain from 0 to 100. At 0 the level is
muted, 50 is unity and 100 doubles the amplitude (about +6 dB). VOLUME
acts on the sum.
TONE opens the wet low-pass filters. SHAPE blends the two sine suboctaves
into saturated, asymmetric switched waveforms inspired by the Boss OC-2.
The switches follow tracked phase to avoid false toggles on bright attacks.
UP +1 is a separate sine voice.

The module ID is 0x45420200. Version 4 keeps the v3 controls and levels.
Check DRY, UP +1 and VOLUME when reopening presets from before v3.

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

### Low strings in v4

The bass tests used regular plucks from [Karoryfer Black and Blue Basses](https://github.com/sfzinstruments/karoryfer.black-and-blue-basses/tree/6e7d674cdb41be7a54dbccb15472401ad01099b9/Samples).
The host tracker found the correct first pitch within 60 cents on 99/99
BASS attacks (B0–A1) and 54/54 GUITAR attacks (E1–A1). On the translated
package, median SUB -1 onset from 5% of each input peak was 72.3 ms and
69.3 ms respectively. The largest sustained errors over 200–550 ms were
31.5 and 14.7 cents.

On 300 simulated string changes with overlapping recordings, v3 sometimes
chose twice the correct period. The number of transitions with over 5 ms
of estimates more than 850 cents low fell from 12 to 0, excluding estimates
within 70 cents of the previous note. This monophonic test still allows
gaps during acquisition. Two sustained notes can confuse the tracker.

Strict COMPUMULATOR, 0.7.5 Legacy, 360 MHz, DMA8, 48 kHz, 2,452 bytes of
state. On 24,000 frames of darkblack_e2_f_rr1 (sounding E1), isolated
SUB -1 measured about 20.7 Hz in both ranges. CPU0 IRQ was 3.446% empty,
6.715% in GUITAR and 6.450% in BASS with SUB -2 at 35 and UP +1 at 65.
No late blocks or DMA gaps occurred. Hardware timing and listening remain
unverified.
