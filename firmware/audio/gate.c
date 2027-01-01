// SPDX-License-Identifier: GPL-3.0-only
#include "gate.h"
#include "raw.h"

const uint8_t gate_threshold_order[] = {
    0, 1, 26, 27, 2, 28, 29, 3, 30, 31, 4, 32,
    33, 5, 34, 35, 6, 36, 37, 7, 38, 39, 8, 40,
    41, 9, 42, 43, 10, 44, 45, 11, 46, 47, 12, 48,
    49, 13, 50, 51, 14, 52, 53, 15, 54, 55, 16, 56,
    57, 17, 58, 59, 18, 60, 61, 19, 62, 63, 20, 64,
    65, 21, 66, 67, 22, 68, 69, 23, 70, 71, 24, 72,
    73, 25
};
const uint8_t gate_attack_order[] = {0,5,6,1,7,2,3,4};
const uint8_t gate_release_order[] = {0,5,6,7,1,2,3,4};

unsigned gate_position(const uint8_t *order, unsigned code)
{
    // All three order tables are permutations of the validated code range.
    unsigned pos=0;
    while (order[pos]!=code) ++pos;
    return pos;
}

const char *const gate_attack_label[] = {"AUTO", "1 ms", "4 ms", "12 ms", "30 ms", "0.1 ms", "0.5 ms", "2 ms"};
const char *const gate_release_label[] = {"AUTO", "40 ms", "100 ms", "250 ms", "600 ms", "1 ms", "5 ms", "15 ms"};

// One-pole time constants at the experimental 48 kHz operating point.
static const float attack_coeff[] = {0, .020618f, .005195f, .001735f, .000694f, .188064f, .040811f, .010363f};
static const float release_coeff[] = {0, .000521f, .000208f, .0000833f, .0000347f, .020618f, .004158f, .001388f};
// Short tails still bridge the zero crossings of a low B.
static const unsigned short hold_frames[] = {960,960,960,960,960,384,480,672};
static const float decay_coeff[] = {.002f,.002f,.002f,.002f,.002f,.005195f,.003466f,.002601f};

// Peak amplitude in signed 24-bit PCM: 2^23 * 10^(dBFS/20). Slot zero is AUTO.
static const float threshold_pcm[GATE_THRESHOLDS] = {
    0.f,
    529.285f, 747.635f, 1056.063f, 1491.729f, 2107.123f,
    2976.390f, 4204.263f, 5938.680f, 8388.608f, 11849.224f,
    16737.473f, 23642.310f, 33395.650f, 47172.609f, 66633.082f,
    94121.730f, 132950.477f, 187797.541f, 265271.077f, 374705.355f,
    529285.383f, 747635.475f, 1056063.178f, 1491728.889f, 2107123.061f,
    593.868f, 666.331f, 838.861f, 941.217f, 1184.922f,
    1329.505f, 1673.747f, 1877.975f, 2364.231f, 2652.711f,
    3339.565f, 3747.054f, 4717.261f, 5292.854f, 6663.308f,
    7476.355f, 9412.173f, 10560.632f, 13295.048f, 14917.289f,
    18779.754f, 21071.231f, 26527.108f, 29763.904f, 37470.536f,
    42042.632f, 52928.538f, 59386.797f, 74763.547f, 83886.080f,
    105606.318f, 118492.237f, 149172.889f, 167374.734f, 210712.306f,
    236423.096f, 297639.044f, 333956.500f, 420426.324f, 471726.094f,
    593867.967f, 666330.818f, 838860.800f, 941217.298f, 1184922.375f,
    1329504.771f, 1673747.342f, 1877975.405f
};

static inline float stereo_peak(const int32_t *detector)
{
    int32_t l = pcm24(detector[0]), r = pcm24(detector[1]);
    float left = l < 0 ? -l : l;
    float right = r < 0 ? -r : r;
    return left > right ? left : right;
}

// Sample the detector once per slice. In bypass use the same raw peak
// without running the gain path or changing any of its state. Keep only the
// three highest 200 ms maxima, discarding two potentially contaminated windows.
void gate_listen(GateLearn *l, const int32_t *raw, float envelope, unsigned frames)
{
    unsigned total=l->frames;
    if (total>=GATE_LEARN_FRAMES) return;
    if (l->phase>=frames) l->phase=0;
    float level=raw ? stereo_peak(raw+2*l->phase++) : envelope;
    if (level>l->peak) l->peak=level;
    l->window+=frames;
    if (l->window>=GATE_LEARN_WINDOW) {
        float peak=l->peak;
        if (peak>=1.f) ++l->valid;
        if (peak>l->first) {l->third=l->second; l->second=l->first; l->first=peak;}
        else if (peak>l->second) {l->third=l->second; l->second=peak;}
        else if (peak>l->third) l->third=peak;
        l->window-=GATE_LEARN_WINDOW;
        l->peak=0;
    }
    l->frames=total+frames;
}

// Foreground only. +6 dB puts the 0.60 close point ~1.6 dB above noise.
// No usable noise or insufficient headroom for that margin leaves the gate alone.
unsigned gate_learn_result(const GateLearn *l)
{
    if (l->frames<GATE_LEARN_FRAMES || l->valid<8) return 0;
    float target=l->third*1.9952623f;
    for (unsigned i=1; i<GATE_THRESHOLDS; ++i) {
        unsigned code=gate_threshold_order[i];
        if (threshold_pcm[code]>=target) return code;
    }
    return 0;
}

void gate_process(SmartGate *g, const int32_t *detector, const int32_t *input,
                  int32_t *output, unsigned frames)
{
    const float manual = threshold_pcm[g->threshold];
    const float attack=attack_coeff[g->attack], release=release_coeff[g->release];
    const unsigned hold=hold_frames[g->release];
    const float decay=decay_coeff[g->release];
    // On preset recall the output is still faded down. Seed the detector from
    // this input block, including a note crossing zero at the first sample.
    if (g->prime && frames) {
        float peak = 0.f;
        for (unsigned i = 0; i < 2 * frames; i += 2) {
            float sample = stereo_peak(detector+i);
            if (sample > peak) peak = sample;
        }
        g->envelope = peak;
        g->open = peak > (manual ? manual : 4096.f + 2.5f * g->floor);
        g->gain = g->open ? 1.f : 0.f;
        g->hold = g->open ? hold : 0;
        g->prime = 0;
    }
    for (unsigned i = 0; i < 2 * frames; i += 2) {
        float peak = stereo_peak(detector+i);
        float previous = g->envelope;
        g->envelope = peak > previous ? peak : previous + decay * (peak - previous);
        // Track quiet portions, limiting upward movement while notes ring out.
        float floor = g->floor;
        if (g->envelope < floor || g->envelope < (g->open ? 16384.f : 32768.f))
            g->floor += (g->envelope - floor) * (g->envelope < floor ? .001f : g->open ? .000012f : .0001f);
        float threshold = manual ? manual : 4096.f + 2.5f * floor;
        if (g->envelope > threshold) {
            g->open = 1;
            g->hold = hold;
        } else if (g->envelope < threshold * .60f) {
            if (g->hold) --g->hold;
            else g->open = 0;
        }
        // At exact unity the gain update is zero. Keep tracking the detector
        // and hold above, but skip the coefficient and float PCM round trip.
        if (g->open && g->gain == 1.f) {
            output[i] = pcm24(input[i]);
            output[i+1] = pcm24(input[i+1]);
            continue;
        }
        float target = g->open ? 1.f : 0.f;
        float coeff;
        if (g->open)
            coeff = attack ? attack :
                    (peak > threshold * 2.f ? .125f : .0104f);
        else
            coeff = release ? release :
                    (g->envelope > threshold * .2f ? .000087f : .00043f);
        g->gain += (target - g->gain) * coeff;
        if (g->open && g->gain > .99995f) g->gain = 1.f;
        if (!g->open && g->gain < .00001f) g->gain = 0.f;
        output[i] = (int32_t)(pcm24(input[i]) * g->gain);
        output[i+1] = (int32_t)(pcm24(input[i+1]) * g->gain);
    }
}
