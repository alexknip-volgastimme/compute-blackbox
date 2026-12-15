#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Quarter-wave tables for the native FFT reference and test stimuli."""
import math

for name, steps in (("hwdsp_sine", 512), ("hwdsp_cab_sine", 64)):
    print(f"static const float {name}[]={{")
    values = [f"{math.sin(math.pi*i/(2*steps)):.9e}f" for i in range(steps+1)]
    for i in range(0, len(values), 8):
        print("    " + ", ".join(values[i:i+8]) + ",")
    print("};")
