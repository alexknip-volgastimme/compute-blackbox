### PERCOLATOR

The buffered HARMONICS control feeds a reduced model of the stock HP-1 complementary 2N404A/2N3565 pair. The germanium clipper includes the unequal shunt resistance. SI and LED use progressively higher symmetric knees, and OFF leaves the transistor stages active. LOW CUT bypasses at zero and rises to 640 Hz. TONE reduces the series resistance of the RAT-style 3.3 nF low-pass as it turns clockwise. VOLUME trims only the wet path. DRY LEVEL retains the two original input channels. [Stock schematic, page 6](https://aionfx.com/app/files/docs/particle_documentation.pdf)

The original [v2 package](percolator-v2.llfx) retains ID `0x50455243`, the eight parameter coordinates and the original audio implementation. Keep it installed for existing presets. If missing, import this file before recalling them. The hidden BIAS coordinate is retained at the published fixed midpoint in the DSP. HARMONIK FUZZ has its own ID and cannot replace this module in a saved scene.
