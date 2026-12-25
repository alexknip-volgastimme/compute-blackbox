# MISTRESS · Mooer E-Lady

This is a new LLFX identity (ELAD, 0x454c4144). The previous MIST
v4 has a different signal path, Mix law and snapshot layout. Its
[original package](../../archive/llfx/mistress/mistress-v4.llfx) and
[fixture source](../mistress/) retain the original coordinates. Install
ELAD explicitly when replacing the effect in a chain.

## Controls

| Page | Control | Default | Behaviour |
|---|---|---:|---|
| 1 | Rate | 0.85 Hz (53) | 0.045–11.48 Hz exponential, or a note division with SETUP → SYNC ON |
| 1 | Range | 64 | Sets the sweep in Normal and comb position in Filter |
| 1 | Color | 50 | Raises wet gain and positive, band-limited feedback |
| 2 | Mix | 43 | Clean stereo dry at 0, dry/wet blend at 50, wet only at 100 |
| 2 | Volume | 50 | Linear output trim, 50 is unity |
| 2 | Mode | Normal | Filter holds the delay fixed |
| 2 | Manual | 50 | Multiplies the delay by 0.8–1.2 in both modes |
| 2 | Stereo | 0 | Offsets the second read by up to half a cycle in Normal |

As in Chorus BBD, two modulated reads share one mono history and one
feedback source. Stereo zero and Filter use one read after the crossfade.
Version 2 sends each dry channel directly to the mix with only Mix and
Volume scaling. At Mix 0 and Volume 50 the full internal signal passes
bit for bit. The wet path retains its v1 polarity and BBD filters.
The design omits noise, nonlinear processing and self-oscillation.

## Measurement basis

MISTRESS 01, 48 kHz, Fireface UCX loop at −20.43 dBFS peak on the
calibration tone. Pedal return peak through 15:18 was −16.82 dBFS. The
first arrival is inverted. Divide the averaged complex spectra of the two
settled periods by the loop spectrum, correcting for the quarter-amplitude
excitation. Fit the sum of a direct path and a delayed return with a
separate loop filter. Fit the effective delay and filters jointly since
the acoustic peak includes filter phase. The Filter experiment follows
[Mačák, DAFx 2016, section 3](https://dafx16.vutbr.cz/dafxpapers/14-DAFx-16_paper_59-PN.pdf).

| Physical travel | 0 | 25 | 50 | 75 | 100 |
|---|---:|---:|---:|---:|---:|
| Filter wet peak at Color 0, frames | 38 | 105 | 168–169 | 238 | 296 |
| Normal delay P01–P99 at Rate 50, frames | 42–124 | 44–178 | 45–222 | 47–268 | 48–313 |
| LFO Hz at Range 100 | 0.0449 | 0.096 | 0.259 | 0.451 | 11.48 |

Track the first wet peak by windowed correlation after suppressing the
direct arrival. At Rate 100 the excursion contracts to 146–209 frames.
Use a near-triangular oscillator and a smoothed clock-control trajectory.
The second pass (24–28) follows the full Range trajectory despite its
scheduled midpoint, so the Range law uses 15–19. Rate is redistributed
logarithmically across the measured extremes.

Color 0/25/50/75 gave loop coefficients near 0/0.253/0.619/0.845.
The operator held about 90 in blocks 31–33. The extra sweep after the
session produced sustained tones starting near 1.26 kHz. Limit the
digital control to 0.935 before filtering. The loudest physical resonances
are deliberately reduced, by up to about 14 dB RMS in these blocks.

On the reserved chord probes (29 Normal and 30 Filter), the host render
differed from the raw return by −0.16 and +0.78 dB RMS respectively.
Individual third-octave bands in Filter differed by up to 10.4 dB.
Comb notches are sensitive to hand positioning, and oscillator phase was
free-running. These are aggregate checks, with listening on hardware pending.

Run `make build/modules/pedal-effects/elady.llfx` and
`python3 tests/elady.py build/modules/pedal-effects/elady.llfx`.

## Execution budget

State 2,152 bytes including the float history, package 3,190 bytes.
COMPUMULATOR strict, BlackBox Legacy 0.7.4, 360 MHz, DMA8, 12,000
frames of the default impulse/pluck. The full audio IRQ occupied 8.47%
CPU0 at defaults and 10.39% with Rate, Range, Color and Stereo at 100.
IRQ peaks were 22.95 and 26.26 µs. Both runs held DMA8 with zero late,
overwritten or masked blocks. These figures include the audio engine.
