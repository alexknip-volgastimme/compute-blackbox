# QUADRAMASCHINE v2

Four pitch voices share the mono input at this point in the chain. DRY passes
the stereo input directly. WET controls the sum of the four panned voices.
The factory sound adds one centered fifth at −3 dB to the original input.

Install on COMPUTE 0.8.1 or newer (LLFX UI 3, ABI 1.4). This generation has
ID `0x514D4731`. The [v14 archive](../../../archive/llfx/quadramaschine/v14/)
contains the original [installable package](../../../archive/llfx/quadramaschine/v14/quadramaschine.llfx),
sources and manual. To play a v14 preset, install that package separately
as a local file in Sound Editor. No preset or MIDI mappings are migrated.
Keep a backup before removing either package.

In v2, each voice has its own column in Sound Editor and its own menu on
the pedal. Update QUADRAMASCHINE in Library to see the new layout.
The DSP, saved parameter positions and MIDI assignments are unchanged from v1.

![QUADRAMASCHINE in Demo Editor with four voice columns](../../../docs/evidence/quadramaschine-v2.png)

## Playing

| Menu | Controls |
| --- | --- |
| Main | WET OFF or −60 to +12 dB, DRY OFF or −60 to 0 dB, DRIVE 0–100%. Both levels start at 0 dB. |
| HARMONY | MODE starts at CHROMATIC. DIATONIC exposes KEY, SCALE and GLIDE. DETUNE works in both modes. |
| VOICE A–D | Each voice has its own interval, VOL (−56 to +6 dB) and PAN (L100 to R100 in steps of 10). OFF retains level and pan. A starts at +7 ST and the others at OFF. All start at −3 dB and CENTER. |
| DISTORTION | DRIVE, SHAPE and FOLD start at 0%. The main DRIVE and this DRIVE share one value and MIDI assignment. Sound Editor shows it once. |

CHROMATIC shifts by −24 through +24 semitones (ST) without pitch detection.
DIATONIC shifts by −14 through +14 scale steps (D) in the selected key and
scale, initially C major. +2D means a third, +4D a fifth. The harmonizer
tracks a single fundamental from RAW INPUT. Play one clear note for reliable
scale selection. The pitch shifter itself can process polyphonic material.

Each voice stores one six-bit interval. Zero means OFF in either mode.
For codes 1–49, ST = code − 25 and D = round(ST × 7/12), ties away from
zero. Switching modes leaves the code intact. The encoder and editor skip
consecutive identical labels. For MIDI automation use the full code range.

GLIDE defaults to 25%. It controls pitch hysteresis, passing-note hold and
confirmation time. Try higher values for fretless slides and vibrato. A
confident onset can select a new degree immediately. Once selected, the
interval follows the player's continuous intonation. The source stays in
tune with the performance. The detector adds no lookahead.

DETUNE spreads active voices in A–D order around their intervals. At D cents
(0–50, default 0), one voice stays centered, two get ±D, three get −D, 0,
+D, and four get −D, −D/3, +D/3, +D. Set the intervals to zero for an ensemble.

DRIVE boosts each shifted voice by up to 48 dB before individual level and
pan. SHAPE attenuates negative excursions before clipping. FOLD mixes in a
repeated triangular fold of the preamplified signal. The two controls work
together. A two-phase shaper, low-pass decimation, DC removal and up to
20 dB of wet compensation limit artifacts and gain changes. At DRIVE zero
the shaper is bypassed after a 5 ms ramp. Reduce WET if coherent voices
or heavy folding overload a later effect.

## Implementation and checks

The fixed-window POLY engine uses SOLA and cubic interpolation. Downward
shifts read the shared input history. Upward shifts use a normalized
21-tap FIR and a filtered history per distinct pitch. Coincident voices
share processing until they diverge. Clean unison skips the pitch engine.
All processing runs on CPU0 with DMA8 support. There are 22 controls in
124 bits of a 16-byte snapshot. Private state is 48,036 bytes, down from
160,884. The package is 18,644 bytes. The extra menu group adds 16 bytes compared with v1.

In a delay-free dual-engine build, 24 matched MONO/POLY pairs covered
one, two and four voices, up, down and mixed shifts, both modes, guitar
DI and low B. The maximum measured MONO saving in sampled LLFX time
was 2.79%, below the 10% threshold. The final package contains only POLY.

Run from the repository root with the PI32 tools and FFmpeg available.

```sh
make quadramaschine-test
python3 tests/quadramaschine_compumulator.py build/m12-unified/COMPUTE-0.8.1-Legacy-BlackBox.fwsc build/quad-check
```

The strict test uses 360 MHz, FIXED8 and MINIMAL with 12,000 frames from
the archived guitar DI. It also loads v14 at POLY, TIME 0 and FDBK 0.
Hardware timing, fretless feel and the sound of the experimental distortion
controls still need listening tests.
