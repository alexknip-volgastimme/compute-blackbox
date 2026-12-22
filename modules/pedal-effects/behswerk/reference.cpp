// SPDX-License-Identifier: AGPL-3.0-only
// Reference probe for the pinned NoAmp checkout, with controls in LLFX order.
#include "src/dsp/V1EarlyDSP.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv)
{
    if (argc != 8) return 2;
    const auto knob = [argv](int i) { return std::atof(argv[i]) * 0.01; };
    nalr::V1EarlyDSP model;
    model.prepare(48000, 256);
    model.setOversamplingFactor(std::atoi(argv[1]));
    model.setParams(knob(2), knob(6), knob(7), knob(3), knob(4), knob(5));
    // The donor updates the dry delay one block after applying the OS factor.
    double data[256] = {};
    model.processBlock(data, 256);
    model.processBlock(data, 256);
    while (auto count = std::fread(data, sizeof(double), 256, stdin)) {
        model.processBlock(data, static_cast<int>(count));
        if (std::fwrite(data, sizeof(double), count, stdout) != count) return 1;
    }
    return std::ferror(stdin) ? 1 : 0;
}
