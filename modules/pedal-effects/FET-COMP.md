# FET COMP v3

Guitar-oriented 1176-inspired compressor, not a component-level emulation.
Four continuous controls: COMP (35%), ATTACK (2.1 ms), RELEASE (100 ms), VOLUME (0 dB).
4:1 ratio, 3 dB soft knee, threshold mapped from 0 to -48 dBFS (25%: -24 dBFS, 50%: -32 dBFS, 75%: -40 dBFS), static 75% makeup calculated from the same transfer curve at -18 dBFS peak. At COMP 100% the nominal automatic makeup is +16.875 dB; VOLUME remains an independent output trim.
The 35 Hz sidechain high-pass and linked peak detector preserve stereo image; no audio-path filtering.
180 ms reduction memory extends release toward 2.5x for sustained deep compression.
No saturation, lookahead, oversampling or buffers. 52 bytes per instance; zero algorithmic latency.
All control coefficients updated only on edits; no libm in audio loop. Target DMA8; actual timing requires COMPUMULATOR/hardware verification.
Run `python3 tests/fet_comp.py` for native checks and pass the built LLFX path for PI32 instruction-model checks.
