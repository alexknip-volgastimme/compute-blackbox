# ROCKMAN AMP v1

LLFX `0x524B5841`, AMP, mono in / stereo out at 48 kHz. The amp core is shared with ROCKMAN DIST. Factory settings are DIST, GAIN 50, TONE 50, CAB ON, CHORUS 100%, VOLUME 30. CLN2 ignores CAB. The dry path keeps the original one-frame latency.

## Rev. 10 chorus

- Board 100 uses one MN3007 and a triangle from IC107A/B. The R158/R159 thresholds and loaded R161–R163/C129 integrator give 0.570 Hz at nominal values. The ICM7555 frequency depends on the control voltage and timing capacitance, and the CD4013 divides its output by two. The model uses a quadratic fit to the 7555 period versus control voltage and calibrates the delay extrema to the 17–23 ms range reported by a Rev. 10 schematic coauthor. The patent gives approximate values of 0.5 Hz and 15–20 ms. The chosen delay range and nominal triangle rate have not been measured on a physical X100. [Rev. 10, sheet 1](https://music-electronics-forum.com/filedata/fetch?id=975214&d=1671672186) · [Rev. 10 delay discussion](https://forum.pedalpcb.com/threads/rockman-x100-rev-10-schematic-release.18863/page-3#post-376841) · [US4584700A](https://patents.google.com/patent/US4584700A/en)
- The wet path models the input coupling, IC106A feedback network, R148/C124 input filter, MN3007 delay and clock-dependent hold loss, and C126/IC106B reconstruction filter. The model uses the listed 150 kΩ R145 variant, small-signal gain near unity for the MN3007 and the two 4.7 kΩ output legs in parallel for the postfilter source resistance. The BBD hold loss uses a three-tap approximation to the sinc response. The two op-amp inversions give the wet signal the same polarity as the main signal. The analog prefilter has about +15 dB of gain near 6 kHz before the reconstruction filter. A 24 kHz implementation would need additional anti-alias and reconstruction stages to retain the response. The single line runs at 48 kHz with fractional reads. [Rev. 10, sheet 1](https://music-electronics-forum.com/filedata/fetch?id=975214&d=1671672186) · [MN3007 datasheet](https://www.experimentalistsanonymous.com/diy/Datasheets/MN3007.pdf)
- In CHORUS ONLY mode, the left channel uses R206/R207 (39 kΩ dry, 120 kΩ wet). The right channel uses R202/R203 (120 kΩ dry, 39 kΩ wet). At equal input levels the mixer weights are L = 120/159 dry + 39/159 wet and R = 39/159 dry + 120/159 wet. With the modeled wet-stage gain around 1.04 at 200 Hz, the effective split at that frequency is about 75/25% on L and 24/76% on R. The mono fold is half dry and half filtered wet. A common output gain is folded out and VOLUME follows the stereo mixer. [Rev. 10, sheet 2](https://music-electronics-forum.com/filedata/fetch?id=975214&d=1671672186)
- CHORUS interpolates between the direct path on both channels and the fixed stereo matrix. The mix takes up to 20 ms to ramp. When turning on after zero, the delay fills before the ramp starts so that only fresh audio reaches the stereo mix. At settled zero, processing skips the delay, oscillator and filters. The ring remains allocated per instance.

## Verification

[check.py](check.py) runs 72 exact host comparisons against the shared mono path, tests mode and control changes, verifies that CLN2 ignores CAB, and checks the stereo matrix, mono fold, LFO cycle, delay extrema and mix transitions. With the matching FWSC and ELF it compares the published DIST PCM to AMP at 0% and compares host PCM to PI32 at both endpoints. The capture accounts for the 16-frame transport and the firmware Master gain. It also exercises MIDI edits from a cold CHORUS = 0 setting.

COMPUMULATOR strict on Legacy and Modern COMPUTE 0.9.7 built from base `c5ad45b05d7c2146f7fb64e21b7e85d678be2abc`, 360 MHz, DIST / GAIN 50 / TONE 50 / CAB ON / VOLUME 30. Both DMA profiles select 8 frames in both builds. The table shows Legacy results.

| Profile | CHORUS | CPU0 IRQ | CPU0 firmware | IRQ peak | Minimum slack |
| --- | ---: | ---: | ---: | ---: | ---: |
| FIXED8 | 0% | 9.315% | 13% | 16.90 µs | 149.77 µs |
| FIXED8 | 100% | 12.010% | 15% | 21.32 µs | 141.30 µs |
| MINIMAL | 0% | 9.349% | 13% | 18.18 µs | 147.80 µs |
| MINIMAL | 100% | 12.043% | 16% | 22.68 µs | 141.25 µs |

No deadline misses, late or overwritten blocks, discarded frames or diagnostics. During MIDI edits the highest IRQ peak was 26.86 µs and the minimum slack was 139.81 µs. First response was 17 frames through the complete digital path at both endpoints, equal to DIST. LLFX is 3,382 B including 2,904 B of code, with 4,604 B of instance state (4,424 B for the delay line) and no split state. The first instance uses 8,000 B with 16-byte alignment, and each additional instance uses 4,608 B of state when sharing the image. Peak sampled audio IRQ stack was 944 B for the static 100% test. These are emulator and package measurements. Physical Black Box and X100 measurements remain open.

```sh
python3 docs/evidence/rockman-amp/check.py
sh tools/build.sh m12-unified
python3 docs/evidence/rockman-amp/check.py --firmware build/m12-unified/COMPUTE-0.9.7-Legacy-BlackBox.fwsc
```
