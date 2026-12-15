# REPEAT

A foot-controlled rhythmic sample repeater for COMPUTE, 48 kHz stereo. Leave
the module enabled in the chain: by default the signal is dry and the right
foot switch engages repetition for as long as it is held. The host's normal
scene/foot arbitration still applies.

- **Main:** GRID (1/16 by default), VARIATION (0 steps), VAR. RATE (AUTO), MORE.
- **MORE:** VOLUME (0 dB; −12 to +12 dB during the effect), DECAY (0%),
  MIX (100%), PITCH, FILTER, TIMING.
- **PITCH:** PITCH ±12 semitones, PITCH DECAY bipolar (up/down at up to
  two semitones per repeat, accumulated pitch limited to ±24 semitones).
- **FILTER:** off by default; FREQ and WIDTH shape the wet-only band-pass.
- **TIMING** (AUTO only): INTERVAL, OFFSET, GATE, CHANCE; one scrollable
  list, with native Back at the bottom. Offset wraps within interval and
  gate is bounded by interval.
- **SETUP:** SYNC BPM/TIME (BPM by default), TRIGGER
  MOMENTARY/LATCH/AUTO (MOMENTARY by default), TRIPLETS (BPM only).
  LATCH toggles on subsequent presses. AUTO repeats periodically and
  releases the foot claim. With BPM and valid host beat phase, its local
  4/4 interval clock starts at the next quarter note; the host does not
  provide bar position. TIME uses milliseconds.

VARIATION selects an integer radius (0–15 adjacent GRID choices) on either
side of the base grid, clipped to available divisions. At 1/16 with triplets
off, depth 1 chooses among 1/32, 1/16 and 1/8; depth 0 fixes the grid.
The same radius applies to triplet and TIME choices, with no wraparound.
VAR. RATE AUTO chooses
on each repeat, CAPTURE chooses once per capture, and the timed modes
reselect on the specified interval at a repeat boundary. The original BPM,
triplet and TIME grid selections are retained independently.

Version 2 keeps the original parameter index and seven-bit snapshot field,
but changes VARIATION from percent to steps. Old nonzero values need review:
1–15 are read as steps, values above 15 clamp on live update or restore to
0 on ordinary LLP recall. Zero and all other parameter coordinates are unchanged.

Seam and engagement ramps are always enabled (no Clicks control). Pitch
changes resample the capture independently of repeat scheduling. VOLUME
and MIX have smoothed changes; the inactive path is unmodified. At full
boost the downstream graph must have adequate headroom.

The GLITSCHMASCHINE copy-on-write recorder is reused: 53.3 ms of PCM16
recent history and approximately 800 ms total, with compressed older
history. Longer grid durations tile a shorter, power-of-two subdivided
capture; the repeat scheduler itself retains the selected musical period.
This is a deliberate memory tradeoff, not a fully uncompressed long looper.
State 64,164 bytes, no CPU1 worker, imports, or added declared latency.

Requires the UI v2 tree host (0.4.6+); 0.4.7 provides native scrolling,
including the final Back entry. Run the native regression with
`JIELI_TOOLCHAIN=<toolchain> make build/modules/pedal-effects/repeat.llfx`
and `JIELI_TOOLCHAIN=<toolchain> python3 tests/repeat.py build/modules/pedal-effects/repeat.llfx`.
The regression exercises host C and the translated PI32 image at DMA8/16;
hardware IRQ deadlines and physical switch/UI tests remain unverified.
