### AMPERE DISTORTION

AMPERE follows the supplied Ampere Distortion v4 schematic at 9 V. The first 2N5089 uses the nominal 7.2 kΩ emitter resistor and 2.2 MΩ collector-to-base feedback. The Bass rheostat bypasses the 2.2 nF capacitor and the upper Gain segment. The model solves that parallel network, the lower Gain segment and its 10 kΩ foot resistor against the varying input load of the Darlington. The 22 nF C8 integrates the signed base-port current. The asymmetric T1 transfer includes forward conduction through the collector-to-base 1N914 and positive-drive saturation. The passive Tone network includes C1, C5 and the input load of the final emitter-degenerated 2N5089.

BIAS adjusts the relative swing of the Darlington saturation and feedback diode branches. At 50 the transfer matches v1. The v2 wet trim is 0.8× across the Volume range. Dry Level remains independent.

Calibration is internal to `source/ampere.c`. The pot positions use linear resistance interpolation because the drawing omits tapers. Input voltage, output conversion, transistor headrooms and the reduced T1 base/diode characteristic are nominal engineering estimates. The output pot is modeled with a high-impedance external load. The wet signal is polarity-aligned before parallel mixing and the sum retains the int32 headroom of the LLFX entry.

The archived library binary is `ampere-v3.llfx` (ID `0x414D5034`).
