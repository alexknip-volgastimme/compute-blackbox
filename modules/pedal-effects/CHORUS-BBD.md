# CHORUS BBD

Model of Alex Knip's analog chorus at 48 kHz. Profiled from the mixed output.
One continuously swept delay, positive feedback, optional second read head.
No clock leakage or noise generator. The model describes the recorded audio,
without assuming a particular clock chip or an electrical LFO waveform.

## Controls

Version 2 uses 0–100 for Depth, Feedback and Stereo. For a v1 preset,
multiply just these three values by ten. There is no automatic conversion.

| Panel | Range | Default | Action |
| --- | --- | --- | --- |
| Rate | 0.50–6.65 Hz | 1.03 Hz | Exponential. With SETUP → SYNC ON, Rate selects a note division. |
| Depth | 0–100 | 70 | Zero holds the line still. Increasing depth also shifts the mean delay. |
| Manual | 0–100 | 42 | Continuous base delay from 0.20 ms through 9.09 ms at centre to 35.26 ms. |
| Mix | 0–100 | 50 | Dry through wet, with a gain correction around the centre. |
| Feedback | 0–100 | 50 | Zero breaks the loop. 20 approximates the repeats at the pedal's minimum setting. |

| More | Range | Default | Action |
| --- | --- | --- | --- |
| Volume | 0–100 | 60 | Post-mix trim. Zero mutes, 50 is unity and 100 is +6.02 dB. |
| Stereo | 0–100 | 0 | Add up to half a cycle to the right wet tap. Both outputs share one mono history. |
| Feedback Mode (FB MODE) | Original / Flanger | Original | Original favours the upper mids. Flanger uses a flat return from the read head and reduces input to the loop at high regeneration. |
| Saturation | 0–10 | 10 | Zero bypasses both waveshapers. Ten applies the voltage-calibrated fit. |
| Dry Path | Original / Clean | Clean | Original adds the input stage and bass roll-off to the stereo mid. Clean leaves dry untouched. The wet feed is identical. |

The primary tap alone drives feedback. Stereo zero and stationary delay disable
the second tap after a short fade. Stereo side information passes through dry.
At Clean, Mix 0 and Volume 50 the input is bit-exact. The neutral Flanger loop
keeps the first wet pass filtered. At high feedback reduce Volume before
sweeping Manual, especially at short delays.

## Measurement and implementation

Series 02 A03–A14 and B01–B17 provide delay trajectories. Each cycle has
separate falling and rising polynomial segments. The model interpolates shape,
excursion and offset at control rate and moves each fractional tap every sample.
The slowest measured shape extends down from 0.666 Hz. For fast clock sync above
6.65 Hz the excursion narrows to limit read velocity. The long-range peak near
98 ms is inferred from clock leakage in B15. The region below 2.6 ms is an
extension for flanging. The physical switches and Mix law are omitted.

The ring has 5120 signed PCM16 words at 8192 units per volt. Arithmetic uses
float and the SDK Black Box voltage reference. Two asymmetric nonlinear
residuals with matched emphasis approximate the direct A01 and delayed A02
tone windows. The wet filter uses a 4.9 kHz sixth-order low-pass followed by
delay-dependent loss. The C02–C08 repeats informed the Original loop contour.
The circuit topology and exact onset of a whistle on music remain uncertain.

State is 10432 bytes including the ring. The synchronous CPU0 path needs no
worker or lookahead. Reset invalidates history by age. Run from the repository root

```sh
make build/modules/pedal-effects/chorus-bbd.llfx
python3 tests/chorus-bbd.py build/modules/pedal-effects/chorus-bbd.llfx
```

The test covers physical voltage levels, delay limits, bandwidth, reset, stereo
and saturation bypass, both feedback paths, transitions, block-size invariance
and the actual packed PI32 entry. Model timing and host comparisons do not
establish hardware acceptance.
