# XTC AMP v3

Inspired by the Blue channel of the Bogner Ecstasy 101B.

Mono CPU0 at 48 kHz, normal Blue mode. Add a cabinet downstream. GAIN and
VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, RESONANCE and BOOST share the
main control list on the pedal and in Sound Editor. The host supplies SETUP.

## Offline references

Use the full 8-channel WaveNet in each 48 kHz NAM 0.7.0 SlimmableContainer
(max_value 1). The SHA-256 values below identify the unpacked inputs.

- [dsiwek, Blue at noon](https://www.tone3000.com/tones/bogner-ecstasy-101b-blue-channel--100/),
  model 431317, `4effe451388f9e3aa633e1208b8f608ab7afbbd506b1f8f121f83bd1f4c68016`.
  Gain, Bass, Middle, Treble and Volume at 5, Presence at 7. This is the
  only absolute reference. The reported training ESR of 0.0016 concerns
  the capture itself.
- [nissy, 101B](https://www.tone3000.com/tones/bogner-ecstasy-101b-121664),
  Blue 972585, `4126d6c575920123b9651166146e8f8a6cec283c23f26e8fbf464e329c3d6be2`,
  and Blue Boost 972587, `cffb0f49ef8e3d5ca59566ef3845edb2c85625545d1628642187e57fc4514f0d`.
  Structure H, Excursion A/B L, Plexi off, Volume 11 o'clock, Gain and
  Treble 10, Middle 11, Bass 11:30, Pre EQ B1. Only the within-pair change
  informs BOOST. Preserve input and output scales across both files.

The files provide no common input voltage calibration. Use the same
converter-FS samples throughout without loudness scaling. The separate
loads, amplifiers and recording chains preclude a measured gain sweep.
The control tapers and division into stages are engineering approximations.
No verified component-level schematic was needed to run the model.

## Reproduction

All final coefficients are literals in [xtc.c](xtc.c). Build from the repo
root with the pinned JieLi tools, [manifest](xtc.json) and [UI](xtc.ui.json).

```sh
make -B build/modules/pedal-effects/xtc.llfx
cmp build/modules/pedal-effects/xtc.llfx web/modules/pedal-effects-v1/XTC-AMP.llfx
node tools/llfx-distribution.mjs
```

The audio path uses a high-pass, two input shelves and a low-pass,
then three biased PV52-style round knees with separate coupling filters
at 96 kHz. A filtered positive half-wave adjusts the final stage input.
The quadratic term models unequal swing at its output. There is no
envelope compressor, sag control or cabinet. For a first-order low-pass,
the stored trapezoidal coefficient is tan(πf/fs) / (1 + tan(πf/fs)).
The halfband FIR adds 3.5 frames to the interpolator's 0.5. Total fixed
latency is 4 frames (83.33 µs), excluding frequency-dependent filter phase.

The output has fixed mid shaping, the interacting PV52 relative tone
controls and a linear power-stage approximation with low resonance,
high-frequency roll-off and presence. The relative sections have zero
delta at 50/50/50, presence 70 and resonance 50. The VOLUME 50 setting
gives unity trim. On the DI scaled to −18 dBFS RMS, XTC measured −22.72
dBFS against PV52 at −22.19 dBFS with factory controls.

Fit the absolute path on decaying tones, partials and band-limited noise
across drive levels, then refine asymmetry using stepped sines. Use a
time-domain residual weighted by 1/(0.028 + local reference standard
deviation), with 1200-frame windows in the final pass. Select by held-out
waveform, attack, decay and harmonic behavior. The final implementation
can be rebuilt without training, model files or a parameter exporter.

GAIN maps the lower half to −48.2…0 dB and the upper half to 0…+12.9 dB
ahead of the first knee. For BOOST, a −60 dBFS peak sine gave 11.0 dB
extra fundamental at 160 Hz and 8.9 dB at 1 kHz. With −6 dBFS input the
change fell to 0.2 dB at both frequencies. Use a broad preamp lift
(2.84 times the signal plus 0.69 times its 1 kHz low-pass), slewed over
256 frames. On the DI the nissy pair differed by +0.54 dB RMS.
XTC gave +0.49 dB at GAIN 40 and +0.32 dB at 50.

## Host comparison

Compile xtc.c with -Isdk/llfx -DLLFX_HEADROOM=1 -DLLFX_SAMPLE_RATE=48000.
Zero 216 bytes of state, duplicate the mono samples on both channels,
scale by 8388608 and round to int32. Process in 8-frame slices using
the default snapshot 50,50,50,50,50,70,50,0 followed by eight zeros.
Use the same waveform for offline inference with zero input history.
No time shift or fitted output trim was applied.

The independent guitar DI is the Pitschmaschine test loop
`assets/loops/chug.wav`, SHA-256
`dc070d2ddad9daa3c0f19cda2e184bcd08c620e769bcead8d719dc45a92a255b`.
Decode mono PCM16 / 32768 and use SciPy resample_poly(160,147) from
44.1 kHz. Values are AC RMS in dBFS. Error is 20 log10 of the RMS
residual divided by reference RMS, including DC for that calculation.

| Input scale | dsiwek | XTC | Correlation | Error dB |
|---|---:|---:|---:|---:|
| 1 | −22.80 | −22.64 | 0.9896 | −16.64 |
| 1/4 | −23.53 | −23.58 | 0.9948 | −19.84 |
| 1/16 | −26.59 | −26.81 | 0.9958 | −20.57 |
| 1/64 | −35.00 | −35.36 | 0.9980 | −22.54 |

- Full DI peaks were −14.47 and −14.11 dBFS respectively. On the 12000-frame
  COMPUMULATOR pcm.probe(), XTC differed by −0.55 dB for frames 480–959
  and −0.15 dB for frames 7680–11999. A decaying 110/147/220/277 Hz chord
  gave a 0.997 correlation at 0.09 FS per base tone.
- For each frequency, step a sine from −60 to −6 dBFS peak in 6 dB
  increments, measuring the last 4800 of 9600 frames. At 80, 110, 160,
  250, 400, 630, 1000, 1600 and 2500 Hz, fundamental errors were within
  1.1 dB. Weak signals above 6 kHz roll off earlier. At 630 Hz and
  −24 dBFS, H3 was −7.3 vs −7.1 dBc but H2 was −46.4 vs −24.7 dBc.
  This even-harmonic deficit is the main remaining timbre uncertainty.
- Equal 400 and 450 Hz tones at 0.04 FS each produced 350/500 Hz
  intermodulation at −11.1/−7.0 dBc against −11.1/−7.1 dBc. The sum
  product at 850 Hz was weaker (−26.1 vs −16.6 dBc).
- A 997 Hz, 0.063 FS peak sine gave −51.7 dB nonharmonic energy at
  defaults vs −28.7 dB in a 1× trial with the same analog corners.
  Use the last 48000 of 54000 samples and exclude DC and harmonic bins.
  At GAIN 100 with BOOST the values were −41.7 and −23.7 dB.
- Checked all endpoints, VOLUME mute and 2× output, fast automation,
  silence recovery and both BOOST transitions. A wide-bus stress input
  reached 1.028 FS at the output with all controls up.

## Strict COMPUMULATOR

Built m12-unified from ad8664af0641 (0.8.2-dma, Legacy), 360 MHz.
Prepend 4096 silent frames with a 0.25 FS impulse at frame 64 to
resampled DI frames 24000–47999, round to PCM16. Use
`tools/compumulator.sh run --mode strict --mhz 360` with that input,
the matching FWSC and ELF, and 1500 ms warmup. Set the XTC slot to
GAIN 100, BOOST 1 in the scenario, with other defaults. Run each chain
with dma 8 and "minimal". Require execution of every package and the
full enable mask. The measured build used 3992 bytes for its LLFX package and 216 bytes
for state (224 aligned).

| Chain | Policy | CPU0 IRQ % | Peak µs | Min slack µs | DMA peak/end |
|---|---|---:|---:|---:|---|
| XTC | FIXED8 | 13.439 | 27.21 | 139.45 | 8/8 |
| XTC | MINIMAL | 13.454 | 29.03 | 136.87 | 8/8 |
| XTC → CABINET | FIXED8 | 18.430 | 36.85 | 129.80 | 8/8 |
| XTC → CABINET | MINIMAL | 18.444 | 36.87 | 129.78 | 8/8 |
| TOMMY OD → XTC → CABINET | FIXED8 | 27.025 | 51.77 | 114.89 | 8/8 |
| TOMMY OD → XTC → CABINET | MINIMAL | 27.029 | 51.79 | 114.86 | 8/8 |

No gaps, late or overwritten blocks. Threshold onset through the full
emulated path was 20, 21 and 25 frames respectively. A separate FIXED8
run automated BOOST, GAIN and VOLUME and bypassed and restored the slot
by scene. No diagnostics. Hardware listening remains open.
