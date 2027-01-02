# NATURAL OVERDRIVE v2

Alex Knip’s full-bass ODR-1 model runs at 48 kHz with 96 kHz nonlinear processing. DRIVE, SPECTRUM and VOLUME control the wet signal. DRY MIX adds the original stereo input. MOD defaults to OFF. ON models a 500 kΩ drive pot, silicon feedback and a level-matched germanium shunt. The factory ID is `0x4e4f4431`. Existing presets that use Community ID `0x60000002` still refer to the v1 module.

Build with `make build/modules/pedal-effects/natural-overdrive.llfx` using the pinned JieLi toolchain. The module source and calibration are GPL-3.0-only. [Original circuit references, capture credits and notice](https://github.com/alexknip-volgastimme/COMPUTE-community/blob/09d91e954c1b26895ec2f9ad719bfddee7f94474/effects/natural-overdrive/NOTICE.md)
