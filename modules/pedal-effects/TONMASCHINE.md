# TNMSCHN ALPHA

Polyphonic filter-bank waveshaper, based on Pocket Synth's POLY mode by the
Pocket Synth contributors, GPL-3.0-only:
https://github.com/isod89/pocket-synth/blob/e5934968ec6c397958a5b099883f250e8934672f/firmware/apps/synth/sy_engine.c

24 constant-peak bandpasses, adjustable Q (default 7), 80 Hz to 1140 Hz, at 24 kHz.
Each band follows its own envelope, is normalized and waveshaped, and
optionally produces a divided suboctave and rectified octave. No pitch
tracker or note allocation. Dense chords can produce intermodulation and
octave glitches. The lowest filters have inherent attack/group delay;
one frame of declared resampling latency is not an analog latency claim.

The port changes the rate, coefficient generation, block processing,
reciprocal scheduling, independent dry/wet gain and output tone/DC filtering.
The wet signal is mono; the dry path retains stereo. No core changes.
Default WET is -12 dB to leave headroom for the original summation.

FLATTEN (0–100, default 0) reduces the contrast between active filter bands
without fixing the overall input amplitude. Each band's output envelope can
be lifted toward the strongest band by up to 12 dB. The relative and absolute
noise knees avoid lifting very weak filter leakage or silence; gain is smoothed
and updated with the existing staggered reciprocal. This can increase the wet
sum; trim WET if needed. No extra block buffering.

ATTACK (0–2000 ms) sets the common per-band gain ramp time. Each band
opens immediately on its own envelope onset, with hysteresis; zero bypasses
the ramp. No delayed or random starts, and no spectral-envelope shift.
Envelope updates share the staggered 3 kHz control ticks. Former SPREAD,
ORDER and SHIFT descriptor positions remain hidden and are ignored by DSP,
solely to keep older preset/MIDI assignments from moving.

Q (2–20, step 0.5, default 7) controls the bandwidth of all bands. Lower Q
increases overlap; higher Q separates bands more selectively but increases
ringing and response time, especially at low frequencies. Peak gain is kept
constant. A settled Q adds no filter-coefficient arithmetic; changes update
one band per eight half-rate samples, with four sweeps (~32 ms). No audio
buffers or added declared latency. Default Q retains the original filter bank.

Build:
```sh
python3 tests/tonmaschine.py
sh tools/setup-toolchain.sh
make build/modules/pedal-effects/tonmaschine.llfx
```

The v8 package is in archive/llfx/tnmschn-alpha/. Alpha: pi32 deadline
admission, worst-case CPU load and physical pedal testing still required.
