// SPDX-License-Identifier: GPL-3.0-only

typedef struct {
    float inverter, push, pull, idle, bias, sag_depth, screen_depth;
    float feedback, presence, resonance, transformer, gain, high_end;
} Power;

typedef struct {
    float inverter, push, pull, sag, screen, flux, leakage, feedback, presence, aperture;
    BellMemory load;
} PowerMemory;

static __attribute__((noinline)) void configure_power(Power *k, volatile unsigned model,
                                                      float master, float presence, float resonance)
{
    // Plate and screen supply stiffness, inverter headroom, output bias,
    // transformer core and feedback differ with the circuit family.
    if (model == CLEAN) {
        k->inverter=.85f; k->push=.87f; k->pull=.84f; k->bias=-.25f;
        k->sag_depth=.15f; k->screen_depth=.10f; k->feedback=.31f;
        k->transformer=.10f; k->high_end=.88f; k->gain=2.85f;
    } else if (model == BREAKUP) {
        k->inverter=1.53f; k->push=1.30f; k->pull=1.22f; k->bias=-.28f;
        k->sag_depth=.37f; k->screen_depth=.22f; k->feedback=.19f;
        k->transformer=.25f; k->high_end=.82f; k->gain=2.55f;
    } else if (model == CRUNCH) {
        k->inverter=1.42f; k->push=1.20f; k->pull=1.11f; k->bias=-.39f;
        k->sag_depth=.26f; k->screen_depth=.19f; k->feedback=.12f;
        k->transformer=.20f; k->high_end=.82f; k->gain=2.60f;
    } else if (model == LEAD) {
        k->inverter=1.49f; k->push=1.26f; k->pull=1.20f; k->bias=-.40f;
        k->sag_depth=.17f; k->screen_depth=.13f; k->feedback=.29f;
        k->transformer=.12f; k->high_end=.89f; k->gain=2.60f;
    } else {
        k->inverter=1.53f; k->push=1.34f; k->pull=1.29f; k->bias=-.45f;
        k->sag_depth=.095f; k->screen_depth=.095f; k->feedback=.33f;
        k->transformer=.085f; k->high_end=.90f; k->gain=2.63f;
    }
    k->idle=shape(k->bias);
    k->inverter *= 1.90f*master;
    k->presence=(presence-.5f)*1.36f;
    k->resonance=(resonance-.5f)*1.38f;
    k->high_end=sample_pole(k->high_end);
}

static __attribute__((noinline)) float power_sample(const Power *k, PowerMemory *s, float x)
{
    // Observe the previous secondary voltage. Master is ahead of the feedback
    // summing node, so raising Master cannot raise the loop gain.
    float phase = adaa(&s->inverter,k->inverter*x-s->feedback);
    float screen = 1.f-k->screen_depth*s->screen;
    float bias = k->bias-.10f*s->screen;
    float a = adaa(&s->push,bias+k->push*screen*phase);
    float b = adaa(&s->pull,bias-k->pull*screen*phase);
    float draw = a+b-2.f*k->idle;
    float demand = __builtin_fabsf(a-b);
    lp(demand,demand > s->sag ? sample_pole(.0035f) : sample_pole(.00030f),&s->sag);
    lp(draw,sample_pole(.0014f),&s->screen);

    float primary = restore_aperture(a-b,&s->aperture)*(1.f-k->sag_depth*s->sag);
    float flux = lp(primary,sample_pole(.0037f),&s->flux);
    float secondary = lp(primary-.10f*flux-k->transformer*flux*flux*flux,k->high_end,&s->leakage);
    // Broad electrical impedance peak near the low-E register. Return a
    // shaped fraction of the secondary voltage to the long-tailed pair.
    float reactive = bell_band(&s->load,secondary,LOAD_G,LOAD_H);
    float loaded = secondary+.24f*reactive;
    float high = loaded-lp(loaded,sample_pole(.32f),&s->presence);
    s->feedback=k->feedback*(loaded-k->presence*high-k->resonance*reactive);
    return k->gain*loaded;
}
