// SPDX-License-Identifier: GPL-3.0-only

typedef struct {
    float gain, bias, coupling, bass_loss, plate, grid_return;
    float idle, grid_charge;
} Triode;

typedef struct { float coupling, grid, plate, previous, aperture; } TriodeMemory;

typedef struct {
    Triode stage[6];
    unsigned stages, stack_after, double_rate, gain_stage;
    float sag_depth, makeup, line_level, stomp_level, local_feedback;
    float gain_base, gain_range;
} Preamp;

typedef struct { TriodeMemory stage[6]; float supply, stack_driver; } PreampMemory;

INLINE void triode_configure(Triode *t, float gain, float bias, float coupling,
                             float bass_loss, float plate, float grid_return)
{
    t->gain = gain;
    t->bias = bias;
    t->idle = shape(bias);
    t->coupling = sample_pole(coupling);
    t->bass_loss = bass_loss;
    t->plate = sample_pole(plate);
    t->grid_return = sample_pole(grid_return);
    t->grid_charge = sample_pole(.018f);
}

// Stage gains refer to normalized pickup voltage. The supply is shared by the
// selected preamp, while each coupling capacitor has its own grid current.
static __attribute__((noinline)) void configure_preamp(Preamp *k, volatile unsigned model)
{
    k->local_feedback=0.f;
    k->double_rate=model == CRUNCH ? 2 : model >= LEAD ? 3 : 0;
    k->gain_stage=model >= LEAD;
    if (model == CLEAN) {
        k->stages=2; k->stack_after=1; k->sag_depth=.055f;
        k->makeup=11.f; k->line_level=1.30f; k->stomp_level=.87f;
        k->gain_base=.85f; k->gain_range=2.9f;
        triode_configure(&k->stage[0],k->gain_base,.04f,0.f,0.f,.85f,.00115f);
        triode_configure(&k->stage[1],1.22f,-.045f,.004f,1.f,.82f,.0012f);
    } else if (model == BREAKUP) {
        k->stages=2; k->stack_after=2; k->sag_depth=.18f;
        k->makeup=2.7f; k->line_level=.95f; k->stomp_level=.76f;
        k->gain_base=1.15f; k->gain_range=13.f;
        triode_configure(&k->stage[0],k->gain_base,.10f,0.f,0.f,.81f,.0009f);
        triode_configure(&k->stage[1],1.9f,-.13f,.007f,.93f,.77f,.00085f);
    } else if (model == CRUNCH) {
        k->stages=3; k->stack_after=3; k->sag_depth=.15f;
        k->makeup=2.5f; k->line_level=.93f; k->stomp_level=.82f;
        k->gain_base=1.45f; k->gain_range=24.f;
        triode_configure(&k->stage[0],k->gain_base,.09f,0.f,0.f,.80f,.0012f);
        triode_configure(&k->stage[1],2.65f,-.19f,.011f,.88f,.72f,.00092f);
        triode_configure(&k->stage[2],2.05f,.12f,.0048f,.55f,.81f,.0010f);
    } else if (model == LEAD) {
        k->stages=4; k->stack_after=4; k->sag_depth=.11f;
        k->makeup=1.85f; k->line_level=.75f; k->stomp_level=.65f;
        triode_configure(&k->stage[0],7.4f,.03f,0.f,0.f,.87f,.0015f);
        k->gain_base=.46f; k->gain_range=38.f;
        triode_configure(&k->stage[1],k->gain_base,.11f,.030f,.62f,.72f,.0014f);
        triode_configure(&k->stage[2],2.25f,-.60f,.007f,.92f,.77f,.00095f);
        triode_configure(&k->stage[3],3.05f,.08f,.0095f,1.f,.74f,.00135f);
    } else {
        // 5150 lead cascade: a tight input coupling network, cold stage,
        // frequency-selective local degeneration and final stack driver.
        k->stages=6; k->stack_after=6; k->sag_depth=.085f;
        k->local_feedback=.19f;
        k->makeup=2.1f; k->line_level=.71f; k->stomp_level=.64f;
        triode_configure(&k->stage[0],6.6f,.06f,0.f,0.f,.89f,.0016f);
        k->gain_base=.35f; k->gain_range=22.f;
        triode_configure(&k->stage[1],k->gain_base,-.08f,.028f,.82f,.75f,.0015f);
        triode_configure(&k->stage[2],3.1f,-.65f,.016f,.82f,.83f,.00125f);
        triode_configure(&k->stage[3],2.75f,.15f,.044f,.53f,.78f,.00145f);
        triode_configure(&k->stage[4],2.08f,-.09f,.009f,.73f,.84f,.0016f);
        triode_configure(&k->stage[5],1.65f,.06f,.005f,1.f,.85f,.0016f);
    }
#ifndef RITMIK_REFERENCE
    for (unsigned i=0; i<k->double_rate; ++i) {
        // Half the RC time step. The rational plate pole approximates
        // 1-sqrt(1-pole) to within .007 for these circuit profiles.
        Triode *t=&k->stage[i];
        t->coupling*=.5f;
        t->grid_return*=.5f;
        t->grid_charge*=.5f;
        t->plate=t->plate/(2.f-t->plate*(.36f+.44f*t->plate));
    }
#endif
}

static __attribute__((noinline)) float triode_sample(const Triode *t, TriodeMemory *s, float x, float supply)
{
    // The bypassed part of the cathode network restores gain above its pole.
    x -= t->bass_loss*lp(x,t->coupling,&s->coupling);
    x = lp(x,t->plate,&s->plate)*t->gain - s->grid;
    // Grid conduction loads the source immediately and charges the coupling
    // cap. The grid leak restores bias with a slower, independent time constant.
    float current = x > .79f ? x-.79f : 0.f;
    if (current > 2.f) current=2.f;
    s->grid += t->grid_charge*current-t->grid_return*s->grid;
    x -= .22f*current;
    float transfer=adaa(&s->previous,x+t->bias)-t->idle;
    return -supply*restore_aperture(transfer,&s->aperture);
}
