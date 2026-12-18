# QUADRAMASCHINE

Four independent pitch delays share the mono input at this effect's position
in the chain. DRY passes the original stereo channels. Each voice returns
only to its own pitch shifter. The factory preset uses MONO, CHROMATIC and
Voice A at −3 dB and +7 ST. B, C and D start at OFF.

## Controls

| Control | Behavior |
| --- | --- |
| ALGO | POLY uses the 31.746 ms POLY PITCH window and SOLA. MONO adapts the window and head spacing to the detected period. |
| MODE | CHROMATIC stores a semitone interval. DIATONIC stores a scale degree and exposes KEY and SCALE. Both use the INTERVAL control. |
| SYNC | Master BPM with straight, dotted and triplet divisions. A division longer than one second plays at 1000 ms and displays LIMIT in the live editor. |
| DRIVE | 0–100%, default 0. Boosts each delayed voice independently by up to 256× into symmetric hard clipping before VOL and PAN. Live edits slew in dB over 5 ms. |
| WET | Sum of all four processed voices, OFF or −60 through +12 dB in 1 dB steps. Defaults to 0 dB. |
| DRY | Stereo input level, OFF or −60 through 0 dB. |
| VOL | Per voice, OFF or −56 through +6 dB in 1 dB steps. |
| INTERVAL, DETUNE | Two octaves in either direction and an independent ±50 cent adjustment. Live pitch changes glide over 24 ms. |
| TIME | Direct at zero. Up to 250 ms in 2 ms steps, then to 500 ms in 5 ms steps and to 1000 ms in 10 ms steps. |
| FDBK, PAN | Up to 95% cascading feedback. The pan control positions each voice and its repeats together. |

Tracking reads RAW INPUT in MONO and DIATONIC. It holds the last confirmed note
during releases. POLY CHROMATIC skips the detector. Unison with zero detune
bypasses both grain heads and the pitch FIR after the transition. Clean
downward shifts use shared input history. Upward shifts use a 21-tap
anti-alias filter. Filtered signals and feedback use per-voice history.

Each voice owns a PCM16 line with automatic 48/24/12 kHz storage. When TIME
decreases, the rates switch back at 490 and 245 ms. Within a rate, TIME edits
crossfade taps over 5 ms. A rate change fades out the old history and fades in
the new return after enough samples arrive. At zero time the line skips PCM
writes and reads. Zero-time unison also suppresses the feedback return.

The mixer reserves headroom for coherent voices while preserving boosts above
0 dB. New input injection decreases above 50% feedback. A soft knee protects
delay storage. DRIVE is outside the pitch feedback path. The output trim
after the dry and wet sum follows 0, −3, −9, −15 and −20 dB at 0, 25, 50, 75
and 100%. WET scales the stereo voice sum after panning. DRY scales the
original stereo input. Both controls precede the common DRIVE trim.

The ID remains `0x51554144`. WET occupies DSP bits 216–222 in the
32-byte snapshot. Stable schema 7 assigns it to coordinate 28. Existing
presets default WET to 0 dB while retaining DRIVE, DRY and voice values
according to their saved schema.

## Installation and admission

Use M12-QM-OPT-01 or later for shared tables. The compatible loader validates
one copy of each identical descriptor table. Four voices still have independent
pitch feedback histories and full one-second delay lines. The mirror on the
shared input ring covers the longest tracked window, an outgoing half bass
period, the FIR offset and the cubic stencil. Dry has zero added latency.

M12 has 68,864 bytes of executable SRAM for complete LLFX images. A staged
replacement coexists with the audible graph until publication. With COMPUTRESSOR,
bypassed STRECKWERK and STIMMASCHINE loaded, the largest available span was
40,832 bytes. Replacing STRECKWERK with POLY OCTAVE left 36,736 contiguous
bytes. V9 needed 42,186. V10 fits in either span without moving live code.
Code and labels still travel together, so failed admission keeps the old graph
intact.

With POLY OCTAVE loaded at boot, the contiguous span was 50,464 bytes.
On that layout V9 reached admission. An active duplex USB stream pinned to
MINIMAL DMA8 returned a budget error. FIXED DMA8 ran the same replacement.
M12-QM-OPT-01 can use the peak of an established healthy serial USB route plus
the cost of each newly activated synchronous instance and its dispatch margin.
The old effect is included in that measured peak. The original interval, limit,
fault history and running DMA protection still apply.

## V10 measurements

Strict COMPUMULATOR, 360 MHz, DMA8. Each run rendered the same 148,800
frames of guitar DI at 48 kHz. Mean is CPU0 audio IRQ time as a fraction of
capture time. Peak is the longest individual IRQ. The four-voice runs use
95% feedback, four intervals and delays of 0, 200, 375 and 1000 ms.

| Configuration | V9 mean / peak | V10 mean / peak |
| --- | ---: | ---: |
| POLY, four voices | 59.81% / 136.87 µs | 58.29% / 130.43 µs |
| MONO / DIATONIC, four voices | 59.21% / 126.36 µs | 57.85% / 121.42 µs |
| COMPUTRESSOR → QUADRAMASCHINE → STIMMASCHINE, defaults | 28.25% / 71.18 µs | 27.67% / 81.76 µs |

V9 used 42,186 bytes of the code pool, including 15,286 native bytes.
V10 uses 23,342 bytes, including 14,442 native bytes. Private state falls
from 161,452 to 160,908 bytes. Both versions use DMA8 on these routes.
The default chain has a higher single peak in V10. Its peak remains within
the 166.67 µs deadline. Host A/B tests at zero DRIVE produced identical
samples in MONO, POLY and DIATONIC, including live pitch and feedback edits.

With USB duplex running, the synchronous Flash read during a live library
replacement still interrupts USB packets. In the compact MINIMAL scenario
V9 lost 11 OUT packets and had 12 empty IN tokens. V10 counted 6 and 7.
Continuous playback with the replacement already loaded had zero USB losses.
These are emulator observations. Physical USB service and audio deadlines
require a Black Box.

## Earlier DMA8 measurements

Strict COMPUMULATOR at 360 MHz, 48 kHz. The reported POLY CHROMATIC
configuration has A at +7 ST and B/C/D at unison, with voice delays of
410/162/305/0 ms. V5 also has the 590 ms global return at 76%.
Measurements use the same 72,000 input frames. Mean load is the fraction
of capture time spent in the audio IRQ. Peak is the longest single IRQ.

| Configuration | V5 mean / peak | V6 mean / peak |
| --- | ---: | ---: |
| Reported configuration on recall | 46.75% / 92.82 µs | 33.68% / 64.81 µs |
| Same configuration reached by editing B TIME across both thresholds | 46.85% / 92.96 µs | 33.78% / 65.00 µs |
| With COMPUTRESSOR and four scene changes | 48.78% / 98.00 µs | 35.72% / 76.47 µs |

Private state decreased from 186,116 to 161,452 bytes and the LLFX image from
47,410 to 42,204 bytes. Both versions ran at DMA8 with zero late blocks in
these comparisons. V6 also passed DMA16/32/64/128 and selected DMA8 in
Minimal mode. Four upward POLY voices with 95% individual feedback peaked at
122.82 µs on DMA8. With NEBELMASCHINE and all lines at 12 kHz the peak was
143.23 µs. Impulse peaks landed at 12,000, 24,000 and 48,000 frames.

### Audio recovery

The M8 startup diagnostic reports DMA pair timeout when an unmatched callback
expires during the muted startup check. The original Flash activation path
stopped I2S and reopened the previous graph before adding the requested
module. In two live COMPUTRESSOR removals and re-additions the old build
acknowledged all commands but lost 79 DMA frames. The original hardware
timeout and stuck bypass did not reproduce. These tests found sufficient
CPU and SRAM for the reported chain.

The m8-dma-recover-01 build parks the serializer on silent banks while reading
a module from the library. Repeating the same commands produced four success
acknowledgements, zero DMA gaps and zero late blocks. Six masked DMA completions
fell inside the two muted Flash reads. The stream watchdog now schedules a
muted restart at the original DMA size after a stall. A host driver test
forced the RX/TX separation to half a block during recovery and verified
that the next healthy epoch resumed without rebooting.

Actual callback timing, analog muting and listening still require the pedal.
Reproduce the current package with the pinned JieLi toolchain and a fresh output directory.

```sh
sh tools/build.sh m12-qm-opt
make quadramaschine-test m8-test
python3 tests/quadramaschine_compumulator.py build/m12-qm-opt-01/*.fwsc /tmp/quad-v10
python3 tests/quadramaschine_compumulator.py build/m12-qm-opt-01/*.fwsc /tmp/quad-sweep --sweep build/modules/pedal-effects/quadramaschine.llfx
```
