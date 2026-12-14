# CHORUS ENSEMBLE

A native COMPUTE chorus, independent of legacy CE CHORUS. One master LFO drives 1–6 fractional-delay taps on each active history. RATE 0.02–10 Hz; DEPTH 0–6 ms around a 12 ms nominal delay. DECOUPLE spreads the phase offsets from coincident to evenly spaced. In MONO, WIDTH pans the wet voices symmetrically; dry L/R is retained. STEREO uses independent input histories, with interleaved phase offsets. LOW CUT OFF or 40–800 Hz preserves the original stereo low band even at full wet. TONE is a wet/loop low-pass (100 bypasses), not a circuit-exact BBD emulation. Bipolar FEEDBACK is normalized and maps to loop gain -0.9…+0.9; no intentional oscillation. MIX, LEVEL and SYNC are standard.

Factory: 0.78 Hz, DEPTH 50, VOICES 2, DECOUPLE 50, FEEDBACK 0, LOW CUT OFF, TONE 50, MIX 50, LEVEL 0 dB, MONO, WIDTH 100, SYNC OFF. Two reserved 1024-float histories, 8,508 bytes state in both modes. Synchronous CPU0, zero added block latency; physical DMA admission and musical acceptance remain unverified.

Build: `make build/modules/pedal-effects/chorus-ensemble.llfx`. Host: `python3 tests/chorus_ensemble.py`. PI32: `python3 tests/chorus_ensemble.py build/modules/pedal-effects/chorus-ensemble.llfx`. The dedicated workflow publishes only after host and packaged regressions pass.
