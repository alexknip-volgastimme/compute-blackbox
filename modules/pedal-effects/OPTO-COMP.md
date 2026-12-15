# OPTO COMP v3

A separate COMPUTE guitar/bass compressor derived from FET COMP's control and audio contract. An optical-cell-inspired behavioral model, not an LA-2A circuit emulation.

- COMP: 0–100%, default 35%; same threshold mapping as FET COMP v3: 0/−24/−32/−40/−48 dBFS at 0/25/50/75/100%.
- ATTACK: 1–50 ms, default 10.1 ms; additional 5 ms rectifier smoothing.
- RELEASE: 100–1500 ms, default 304 ms; nominal fast cell time constant.
- VOLUME: −18…+12 dB, default 0 dB. Static makeup compensates 75% of the curve's reduction at a −18 dBFS sine-equivalent peak. At COMP 100% the nominal automatic makeup is +14.625 dB. No AGC.

A stereo-linked full-wave average detector has a 35 Hz first-order sidechain HPF. The transfer curve transitions from 2:1 to 4:1 with a 6 dB soft knee. Independent fast (65%) and slow (35%) reduction states model optical memory: slow charge 350 ms, recovery 600 ms + four times RELEASE. Both act in the log domain. Brief attacks therefore leave much less persistent attenuation than sustained notes. No saturation or added audio delay. Both audio channels retain their image. COMP=0 and VOLUME=0 dB return to bit-exact unity after smoothing.

60 bytes instance state, zero algorithmic latency, no delay buffers, no dynamic allocation, no libm. Target DMA8; PI32 instruction counts are not hardware deadline measurements.

Native and packaged tests: `python3 tests/opto_comp.py [build/modules/pedal-effects/opto-comp.llfx]`. Includes progressive ratio, attack, slow recovery, bass gain modulation, stereo polarity, headroom and DMA8/16/32.
