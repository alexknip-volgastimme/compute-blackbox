# DIGITAL DELAY

DIGITAL DELAY (formerly DDLY) stores a mono PCM16 feedback line and preserves independent 48 kHz stereo dry. The main wet tap feeds back. SPREAD delays the right wet tap by up to 30 ms. The two taps share the same history.

## Delay time and storage

TIME spans 1–1200 ms. With SYNC on, the host Master BPM and selected straight, dotted or triplet division set the time. Both paths clamp to 1200 ms. The packed parameter positions and Module ID are unchanged. Loading a v1/v2 preset or user micro preset with a longer time selects 1200 ms. The standard synchronous tails service gets a 1300 ms horizon.

Up to 800 ms the line records at 48 kHz. Above 800 ms two third-order allpass branches decimate the recording to 24 kHz. Fractional wet taps interpolate linearly. This intentionally reduces the bandwidth of long repeats. A 40,960-word ring and a 512-entry page directory occupy 82,944 bytes. Total private state is 83,108 bytes. The line includes headroom in time for ±15 ms of modulation and 30 ms of spread.

A directory entry describes 128 input frames. New entries can use either rate while the read heads continue through existing history. Upward time glides are bounded by the rate at which usable history grows. Four consecutive short pages qualify the return to full rate, avoiding repeated toggles during fast TIME edits. The audio callback never reallocates or resamples the complete line. RESET invalidates its history by age.

## Signal path

TIME and tempo changes slew the read head. MOD RATE covers 0.05–20 Hz with SINE, SQUARE, S&H and 85/15 SOFT SAW. In v6, HI CUT filters the input and feedback together before each write to the shared delay line. It shapes the first repeat even at zero FEEDBACK and progressively darkens later repeats. The range is 450 Hz to 20 kHz in 50 Hz steps, with bypass at 20 kHz. LO CUT acts only in the feedback path. Neither control filters the stereo dry signal. Feedback reaches 110% with bounded recirculation. A stationary integer delay uses a direct tap, and zero spread shares the left tap. Dry adds no block latency.

Build with `make build/modules/pedal-effects/ddly.llfx`. Run `python3 tests/ddly.py build/modules/pedal-effects/ddly.llfx` for host and packaged PI32 regressions.

## Historical v2 rate layout

MOD RATE uses 161 logarithmic detents rather than 81 (approximately 3.82% per increment). Existing packed v1 presets preserve their original rate by borrowing the unused high bit of the depth byte; their old rate indices are now the even detents. SPREAD is last among visible controls.
