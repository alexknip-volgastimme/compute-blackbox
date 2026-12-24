# Installing QUADRAMASCHINE v14

Download [quadramaschine.llfx](quadramaschine.llfx) as a raw file and add
it from a local file in Sound Editor. This restores the original module
ID `0x51554144` for existing presets. The active library distributes the
separate generation with ID `0x514D4731`.

SHA-256 `28f9e2dd1a3dff7e6c45be2bc8a5ecdfed939cfb8f1c29f4649293f4d5a32d2c`.

The original manual and sources are preserved as shipped. To reproduce
their relative include paths, SDK, Makefile and delay tests, use the
[predecessor tree](https://github.com/alexknip-volgastimme/compute-blackbox/tree/f06a76a3/modules/pedal-effects/quadramaschine)
and run `make build/modules/pedal-effects/quadramaschine.llfx` there.
