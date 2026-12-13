# DAFILTER v3

A vocal synth wah at 48 kHz. Pick a note to move from a narrow “ee” toward an open “ah”. The formants return partway on a sustained note. A fresh attack can start another syllable during release.

## Controls

- YAH sets the starting mouth position. With ENV at zero it is the manual vowel control. ENV and DIRECTION set the distance and direction of the stroke. For DOWN, start with YAH near the open end.
- SPACING moves the upper formant relative to the lower one. Higher DECAY increases damping and broadens both resonances.
- SENS sets the picking threshold and level response. ATTACK sets the opening time. RELEASE controls return toward the sustained vowel and decay of the level follower. SMOOTH rounds the movement.
- LEVEL acts on wet before the stereo MIX. At 100% MIX only the two resonances reach the outputs. The wet exciter and detector read the left input. MIX at zero preserves both dry channels exactly.

## Signal path

Niko Conte’s original Yah Filter JSFX uses 16 equally spaced cosine-weighted taps, including the undelayed tap. Its manual YAH slider is smoothed. The periodic magnitude response repeats every 48000/SPACING Hz at this sample rate. COMPUTE v1 added envelope control. V2 scaled the taps by their absolute sum and started with 37% dry. A sustained input could hold the response nearly stationary.

V3 replaces that FIR with two parallel state-variable bandpasses. A soft asymmetric excitation stage supplies harmonics on round notes. Its drive follows the recent input peak. Pre-emphasis reduces the fundamental before the resonators. Both bands sum with positive polarity. For position t from 0 to 1, the lower centre rises from 265 to 940 Hz while the upper centre falls by 910 Hz from 2030 + 7 × SPACING Hz. This moves the formants toward each other without repeating the peaks across the spectrum.

Control updates run every 16 samples, independently of DMA. A fast peak compared to a slower background estimate starts a smooth opening stroke with an 85 ms retrigger lockout. The stroke recedes to 28% under sustain. Filter tuning ramps at audio rate. Processing uses 164 bytes of private state, CPU0 and zero additional buffering.

The module ID, parameter coordinates, ranges and packed layout are unchanged. Existing snapshots load their saved controls with the new sound. SPACING and DECAY now control resonators. There is no factory bank.

Run `python3 tests/dafilter.py build/modules/pedal-effects/dafilter.llfx` for host and PI32 checks of formant separation, dynamics, repeated attacks, wet isolation, live controls, reset and DMA8/16.
