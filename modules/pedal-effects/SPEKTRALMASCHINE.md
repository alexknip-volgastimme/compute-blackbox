# SPEKTRALMASCHINE — additive motion alpha

Experimental module for hardware audition. 32 independent sine oscillators at 24 kHz, stereo amplitude/pan motion at 375 Hz, no global pitch modulation or IFFT. Software FFT2048 on mono input at 24 kHz is sliced into 256 butterflies per 128-frame worker job. Acquisition includes 150 ms trigger wait and 85.3 ms capture, followed by FFT/peak matching and envelope attack. HOLD/RETRIG/FOLLOW; fast motion uses the same work as slow motion. CPU1 async wet, 20,880 bytes state; dry mix is host-owned. No firmware changes. Native model smoke tests do not establish actual CPU1 timing, DMA8 admission or coexistence with other wet effects. Physical audition and strict timing qualification outstanding; alpha only.

## v4: spectral portamento and motion

GLIDE 0–5000 ms applies finite, independently retargeted ramps (linear Hz) to matched audible partials without resetting oscillator phase. Existing nearest matches are preserved first; remaining partials are matched by relative frequency. All 32 partials can glide; this is not a six-note pitch detector. Zero retains the close-match/fade behaviour. MOTION and VARIATION extend to 200%; RATE extends from 5.5 to 10 Hz while preserving v3 raw values. CAPTURE now RETRIG/FOLLOW; optional native right foot HOLD is momentary and freezes the current spectrum while preserving motion. RELEASE is latched until a successful new capture; exhausted voices are invalidated, so input alone cannot reopen an old spectrum. TAILS is bypass spillover; the host clears held input on bypass. v3 packed presets and micro presets map through the legacy P/10 descriptor, preserving old coordinates including SPREAD→VARIATION; old HOLD selection maps to RETRIG. Private state 21,160 bytes. Native model and host regressions are not physical deadline qualification. No firmware changes.

## v5: RATE numeric control

RATE uses the existing physical Hz numeric-table descriptor, not a choice table. The exact v4 rate mapping (0.13–10 Hz, all 126 detents), saved coordinates, DSP and state are unchanged. The SDK adds a generic quadratic-to-linear display curve; no firmware or editor changes are needed.
