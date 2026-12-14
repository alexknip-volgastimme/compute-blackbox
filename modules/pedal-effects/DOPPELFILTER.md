# DOPPELFILTER v5

A mono envelope-controlled dual resonant filter based on the 2-Dec-2002 EC-4250 Rev 2 schematic. The four controls and their stored coordinates are unchanged: SENSITIVITY (50), DISTORTION (OFF), RESONANCE (50 = circuit damping), and LEVEL (0 dB). No additional controls, buffers, pitch detection, or FFT.

Sources: [EC-4250 Rev 2 schematic](https://guitar-gear.ru/forum/index.php?app=core&attach_id=4911&module=attach&section=attach), [2N5088 model parameters](https://ltwiki.org/index.php?title=Standard.bjt), [Mark Hammer's discussion of decay and fuzz](https://effectslayouts.blogspot.com/2019/04/ehx-bassballs.html).

## Revision 4: DECAY and ENV SOURCE

DECAY ORIGINAL (default) retains the loaded 330k/4.7uF discharge model. FUNK models 84k/4.7uF (395 ms unloaded), keeping the same Q1 load and attack. ENV SOURCE INPUT takes the current mono chain input. RAW (default since v5) uses signed physical ADC PCM24 before gate and all effects through the existing synchronous RAW INPUT port, and falls back to INPUT when no slice is available. Only the envelope detector source changes; the audio and distortion always use the local effect input. The first four control bytes, module ID and 16-byte preset snapshot remain unchanged; the two new selectors append at bytes 4 and 5, with defaults ORIGINAL (0) and RAW (1). Requires firmware with RAW INPUT capability. Two additional floats bring instance state to 100 bytes; no audio buffering or extra latency. Tests exercise sidechain isolation even with fuzz, signed PCM24, fallback and both release rates.

## Revision 3: fuzz output compensation

Apply a fixed -12 dB at the output when DISTORTION is fully on, interpolated with the existing mode crossfade. This is a practical gain-staging adjustment based on pedal listening feedback, not an original-circuit feature. The detector input, drive, control curves, resonance and LEVEL coordinates are unchanged. The detector uses the current effect's mono chain input, not the global raw ADC input. The original shared sensitivity/fuzz coupling remains intentional.

## Revision 2: control network

The two equal-capacitor shunt networks have transfer H(s)=-(G+2Cs)/(G+2Cs+Rf*C^2*s^2), with Rf=470k, C=22nF and 4.7nF. G=1/47k+g_collector. The clean path is inverted; fuzz continues to use the clipped detector output. TPT filters, audio routing, detector HP, input scaling, attack and gain remain unchanged.

V1's linear conductance and estimated 744 ms discharge made the sweep too shallow in practice. V2 uses a numerical DC estimate of Q1, R27=3.3k, the two 5k trim/4.7k dividers and 22k base resistors, Q2/Q3 and the 47k collector shunts. At 25 C, use IS=5.911 fA, BF=1122, BR=1.271, NE=1.394, VT=25.85 mV and ISE=IS. For Q2/Q3, If=IS*expm1(Vbe/VT), Ir=IS*expm1(Vbc/VT), Ic=If-(1+1/BR)*Ir, Ib=If/BF+Ir/BR+ISE*expm1(Vbe/(NE*VT)); solve Ic+Vc/47k=0 and the loaded divider DC equations. Approximate the shunt conductance by (1+1/BR)*(Ir+IS)/VT. Solve Q1 forward emitter current against the shared loaded divider current. The table in the source is a piecewise linear fit of G normalized to 1/47k. No runtime exponential, lookup data section or additional state.

The factory sheet specifies 200/800 Hz trim targets but not input amplitude or detector voltage. Use an explicitly assumed common 2 V envelope reference, with trim fractions 0.589 and 0.506 (from grounded side towards driven side); these are feasible positions, not claimed factory settings. Calculated sweep peaks: 45/211 Hz closed, 49/220 at 1.5 V, 106/390 at 1.75 V, 200/800 at 2 V, 340/1463 at 2.5 V, 444/1950 at 3 V, 605/2692 at 4 V and 929/4174 at 6.88 V. The diode and input-voltage scaling remain approximate. Restore C7=4.7uF, R17=330k discharge, adding the approximate Q1 base-current load, about 0.22 uA/V above 0.43 V; the effective tau at 2 V is ~1.47 s. The nonlinear frequency knee makes audible sweep much faster than the capacitor's full discharge.

This is a reduced quasi-static small-signal model, not a full transient SPICE or measured hardware match. Transistor signal-dependent conduction, op-amp limits and production variation are not modeled in detail. Physical A/B and actual Black Box MINIMAL DMA8 admission/timing remain unverified.

Host and PI32 regression: `python3 tests/doppelfilter.py [build/modules/pedal-effects/doppelfilter.llfx]`. Includes actual filter coefficients at fixed envelope voltages, real discharge trajectory and bass-note amplitude response. No firmware changes.
