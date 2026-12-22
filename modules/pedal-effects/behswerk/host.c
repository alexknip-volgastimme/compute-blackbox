// SPDX-License-Identifier: AGPL-3.0-only
// Volt-domain probe. Divide out the LLFX output trim for circuit comparisons.
#include "behswerk.c"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 7) return 2;
    uint8_t knobs[6];
    for (unsigned i = 0; i < sizeof knobs; ++i)
        knobs[i] = atoi(argv[i + 1]);

    Behswerk state = {0};
    set_controls(&state, knobs);
    const float e8_gain = 2843500.f / 3133537.f;
    double data[256];
    size_t count;
    while ((count = fread(data, sizeof(double), 256, stdin))) {
        for (size_t i = 0; i < count; ++i)
            data[i] = process(&state, (float)data[i], e8_gain);
        if (fwrite(data, sizeof(double), count, stdout) != count) return 1;
    }
    return ferror(stdin) ? 1 : 0;
}
