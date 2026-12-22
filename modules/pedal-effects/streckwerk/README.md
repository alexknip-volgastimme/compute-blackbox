# STRECKWERK

STRECKWERK captures a short instrument fragment on an attack and repeats it as a digital loop or granular stretch. The detector follows both physical RAW INPUT channels before Smart Gate and the effects chain. Capture records the mono sum at the module’s position in the chain. Dry preserves stereo and its original timing.

- **Main.** CAPTURE sets the maximum recording length. Early note release can shorten the recording. In LOOP, WINDOW RAND draws a source window on each new capture or accepted RETRIG and holds it across internal repeats. At zero it uses the full capture. At 100% the lower limit is half of the actual captured duration, never below 5 ms. Intermediate depths interpolate the lower limit toward that floor; selection is uniform over the resulting range without bias toward short repeats. For example, a full 152 ms capture at 50% draws between about 114 and 152 ms, and at 100% between 76 and 152 ms. DETUNE and XFADE can still shorten the audible repeat interval. Changes to WINDOW RAND take effect on the next restart. DETUNE still changes each head's playback speed independently. In GRAIN, WINDOW RAND is hidden and STRETCH RAND is available instead. STRETCH RAND draws one logarithmically distributed stretch factor per new capture or accepted RETRIG. At 100% it spans 1×–128×; at 50%, a base of 32× spans about 5.66×–64×. The same draw is retained across grains and live stretch/depth changes; enabling randomness on a previously nonrandom voice takes effect on its next restart. INF always freezes the scan. SPREAD sets stereo pan variation.
- **Loop overlap.** XFADE starts the next repeat while the previous repeat still plays. At 0% repeats meet edge to edge. At 50% the second repeat enters halfway through the first. At 75% and unison a new repeat enters every quarter-window, with up to four repeats sounding at once. Complementary S-curves soften the join and preserve unity for identical signals. A higher detune can shorten the effective overlap slightly at the top of the range. With WINDOW RAND enabled, repeat spacing follows the source window selected at the last restart. A crossfade may be shortened to fit a short incoming repeat or to free a head before a fifth repeat would enter. XFADE also sets the restart fade as a fraction of the retrig interval, bounded by the available audio.
- **Amplitude.** INITIAL ATK sets the level of the live instrument until the fragment is ready. MIX then sets the dry/wet blend. Use INITIAL ATK at zero and MIX at 100% for fully wet output. AMP ATTACK and AMP RELEASE shape the captured voice.
- **Playback.** GRAIN SIZE sets the nominal grain duration. In GRAIN mode, SIZE RAND picks a new duration at each grain onset. At 0% the duration follows GRAIN SIZE. The logarithmic range widens from GRAIN SIZE toward 5 ms and the available duration (up to 200 ms); at 100% it covers that entire range. The range respects the material available at the selected pitch. WINDOW RAND has no effect in GRAIN. DETUNE is an upper bound in cents. Each LOOP repeat and each GRAIN grain draws its own pitch uniformly from unison up to DETUNE, and keeps that pitch throughout its life, including overlaps. Zero gives exact unison.
- **Trigger.** GATE releases when the input falls quiet. NEXT TRIG sustains until a new capture takes over. RETRIG RATE restarts playback at 0.5–200 Hz or a Master BPM division while preserving the amp envelope. With PEDAL HOLD off, STRECKWERK responds automatically to attacks.
- **Pedal control (v14).** Turn PEDAL HOLD on to start with unprocessed stereo audio. In MOMENTARY, hold the right footswitch to run STRECKWERK. In LATCH, press once to start and again to stop. While enabled, normal capture, MIX, INITIAL ATK and GATE or NEXT TRIG apply. Switching off cancels capture, fades back to dry over 0.5 ms and clears playback. The next press can capture a note already sounding. Older presets with PEDAL HOLD on now use this behavior in place of freezing the previous fragment.
- **Tweaks.** SENS adjusts the input threshold. POLY defaults to OFF in v10. CHANGE FADE sets the single-voice crossfade between captures (0–100 ms). Switch POLY ON for two-voice pads. Each new capture enters with AMP ATTACK while its predecessor plays out its own AMP RELEASE. With GATE, a note already releasing continues from its current level. With NEXT TRIG, release starts when the next captured sound enters. Both voices sum at their envelope levels.

The detector measures the raw PCM24 channels in eight-frame steps. A 24 ms peak follower, a 40 ms crest reference and a previous 12 ms window distinguish picks from beating strings. A 70 ms minimum onset spacing groups a strum. The release detector has independent hysteresis and 12 ms confirmation. LOOP starts recording as soon as detection and bank availability permit. GRAIN skips the first 15 ms (720 samples) after detection to capture the body of the note. This wait overlaps any bank handoff. CAPTURE still sets the recording length. With the default 152 ms capture, LOOP starts after about 152 ms; switching to GRAIN adds the 15 ms settling period. INITIAL ATK controls the live signal throughout the wait and capture. Playback retriggers reuse the recorded fragment. If both voices are sounding, the next attack fades out the oldest voice in up to 2 ms before reusing its bank. A note that ends early needs at least 5 ms of recorded material and gets a brief attack before release. At 48 kHz the detector adds up to one eight-frame quantum to the onset decision, and wet playback waits for the captured fragment. Dry gains no additional frames of latency. Single-voice handoffs use at least 24 frames (0.5 ms) of crossfade.

There are two 200 ms mono PCM16 banks. PCM16 stores the LLFX graph range with three guard bits. The writer fills a free bank incrementally and waits for an in-progress reader handoff before publishing it. Onsets during capture or a bank fade are discarded. Retrig ticks during a fade are also discarded. LOOP uses up to four read heads and GRAIN uses two. Two LOOP players can use at most eight heads, including sample changes and retrig. A releasing voice keeps its playback position when the current note retriggers. GRAIN reads one head through the body of each grain, then crossfades for up to 2 ms (at most one fifth of the window). This limits cancellation between grains that start at different phases. Each grain plays a contiguous section of the recording. The scan cursor wraps between grains, so a series of adjacent grains cannot repeatedly splice the capture end to its beginning during playback. When a grain uses the whole recording, its only available start is the first sample. Grain length shrinks with available material and current reading speed. Pan uses gains of 1 ± pan, so a stereo fold-down by average preserves the wet amplitude. A fully panned voice can reach +6 dB in one lane.

## Factory default (v10)

LOOP, CAPTURE 152 ms, WINDOW RAND 50%, XFADE 24%, MIX 100%, SPREAD 0%, INITIAL ATK 100%, AMP ATTACK 20 ms, AMP RELEASE 250 ms, DETUNE 0 ct, HOLD MODE GATE, RETRIG RATE OFF, PEDAL HOLD OFF, SENS 55, CHANGE FADE 20 ms, POLY OFF. Hidden GRAIN controls retain their v9 values: STRETCH 1×, STRETCH RAND 49%, GRAIN SIZE 102 ms, SIZE RAND 60%. GRAIN DSP is unchanged.

## Installation and verification

Install `STRECKWERK.llfx` from the Sound Editor library. The module uses the M12 declarative layout and a 32-byte snapshot with stable MIDI coordinates. `m12-sequence-live-01` is the published firmware used for qualification. The module is synchronous on CPU0.

With the JieLi toolchain configured, run from the repository root:

```sh
make streckwerk-test
sh tools/build.sh m12-sequence-live
python3 tests/streckwerk_emu.py build/m12-sequence-live-01/*.fwsc \
  build/modules/pedal-effects/STRECKWERK.llfx /tmp/streckwerk-check
```

The C regression uses sanitizers and checks capture timing, short-note completion and release, chord onset grouping, random window bounds, raw-only detection, overlap continuity and per-repeat pitch, foot events, switches between engines, DMA8/16 partitioning, stereo and instance isolation. A sustained-tone regression checks the spread in 20 ms RMS readings with one capture and zero detune, using both 35 ms and capture-limited 177 ms grains. A six-string chord checks retained energy while preserving its natural beating. A four-second held bass note at CAPTURE 82 ms, 16× stretch and GRAIN SIZE 40 ms checks for spurious edges within grain bodies with RETRIG off. The strict qualification loads the actual LLFX into firmware, checks execution, and records the DMA, clock frequency, CPU0 interrupt load and deadline margin. It includes a comparison against stereo RAW THRU, pedal MIDI Learn, stable MIDI CC mapping, scenes, foot gestures and the 200 Hz stress case. The USB editor test writes and recalls the module's 32-byte LLP snapshot and verifies conditional UI controls.

The SDK retains the module ID and the stable coordinates of surviving controls. INITIAL ATK inherits ATTACK LVL. WINDOW RAND inherits the former CAP RANDOM coordinate. The POLY switch preserves both values of the former MAX POLY selector. Existing stored fields retain their values. In older layouts missing a field, the current factory defaults may apply rather than the historical v8 zero defaults. WINDOW RAND retains its original coordinate and is LOOP-only.

Historical pre-v8 qualification: COMPUMULATOR strict mode at 48 kHz and 360 MHz produced the following total CPU0 audio interrupt measurements. The peak column gives the longest interrupt.

| Scenario | DMA8 average | DMA8 peak | DMA16 average | DMA16 peak |
| --- | ---: | ---: | ---: | ---: |
| RAW THRU | 3.22% | 23.99 µs | 1.85% | 30.92 µs |
| LOOP | 10.10% | 43.22 µs | 7.93% | 79.25 µs |
| LOOP, 75% overlap with detune and window variation | 12.58% | 46.96 µs | 10.41% | 86.74 µs |
| GRAIN | 9.33% | 38.23 µs | 7.16% | 79.12 µs |
| GRAIN, 154 ms capture with detune and window variation | 9.26% | 36.30 µs | 7.09% | 72.81 µs |
| GRAIN, held note, 82 ms capture / 16× / 40 ms grain | 7.09% | 33.13 µs | 4.91% | 62.49 µs |
| Same held note, SIZE RAND at 100% | 7.09% | 30.19 µs | 4.91% | 60.93 µs |
| LOOP, 200 Hz retrig | 11.56% | 41.19 µs | 9.39% | 72.58 µs |
| GRAIN, 200 Hz retrig | 11.17% | 41.52 µs | 9.00% | 81.71 µs |
| GRAIN, Sync and live changes | 9.62% | 44.06 µs | 7.54% | 64.26 µs |
| LOOP pad sequence, one voice | 13.64% | 44.50 µs | 11.47% | 83.65 µs |
| LOOP pad sequence, two voices | 16.28% | 49.74 µs | 14.11% | 102.14 µs |
| GRAIN pad sequence, one voice | 8.66% | 38.02 µs | 6.49% | 78.73 µs |
| GRAIN pad sequence, two voices | 10.96% | 38.44 µs | 8.79% | 79.54 µs |

v8–v14 private state is 39,012 bytes including the two recording banks (28 bytes more than v7). The historical measurements above are not v8 qualification results. MINIMAL selected DMA8. Separate guitar, bass and chord DI runs passed DMA8/16. Stress runs also passed DMA32/64/128. Physical pedal timing remains unmeasured.
