// SPDX-License-Identifier: GPL-3.0-only
// NATURAL OVERDRIVE - Alex Knip. Based on the Community v1 full-bass path.
// Circuit and offline calibration credits in COMPUTE-community/effects/natural-overdrive/NOTICE.md.
#include "calibration.h"

_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz graph");
#define INLINE static inline __attribute__((always_inline))

typedef struct { float gain, pole, knee; } Feedback;
typedef struct { float feedback, charge, shunt; } ClipState;

typedef struct {
    float input, makeup, trim;
    float eq[10];
} Controls;

typedef struct {
    // Shared input and both legs of U1A, followed by the SPECTRUM filters.
    float previous, coupling, inputLP, low, high;
    float dc, a, b, c, h, g, band, l, m, n, o;
} Memory;

typedef struct {
    Memory z;
    Controls c;
    ClipState stock, mod;
    Feedback off, on;
    // VOLUME, DRY MIX, MOD. The knob bytes identify the targets exactly.
    // As in volume.h, phase is 0 at reset, 1 at rest, else frames left + 1.
    struct { float gain, step; } ramp[3];
    uint8_t phase[3], knob[3], drive, spectrum;
} Natural;
_Static_assert(sizeof(Natural) == 196, "manifest state");

INLINE float cubic(const float *k, float x)
{
    return ((k[0]*x+k[1])*x+k[2])*x+k[3];
}

// Group the original cubic coefficients with the gain trims so one loop
// evaluates all ten SPECTRUM weights. PI32 addresses them relative to PC.
typedef struct {
    float eq[10][4];
    float drive[4][4];
    uint16_t trim[101];
} Curves;
#ifdef __PI32V2__
#define ODR_TABLE __attribute__((used, section(".text")))
__asm__(".text\n.balign 4\n.Lodr_offset:\n.long odr_curves - .Lodr_offset\n"
        ".local odr_table\nodr_table:\n"
        "r2 = rets\nnop\ncall .Lodr_pc\n.Lodr_pc:\nr0 = rets\nr0 += -12\n"
        "r1 = [r0+0]\nr0 += r1\nrets = r2\nrts\n");
extern const Curves *odr_table(void);
#else
#define ODR_TABLE
#define odr_table() (&odr_curves)
#endif
static const Curves odr_curves ODR_TABLE = {
  .eq = {
    {-0.0928633484f, -0.0258966368f, -0.0635121325f, -0.0332891992f},
    {0.39906526f, -0.0111695796f, 0.266998178f, 0.303678452f},
    {0.0927848771f, 0.181608056f, -0.0924023675f, 0.227597274f},
    {-0.618304462f, -0.384946349f, -0.12461117f, 0.107712726f},
    {-0.094727185f, -0.0790980863f, 0.193297677f, -0.0527124355f},
    {-0.0430063604f, -0.0478752415f, 0.0378722116f, -0.0170120255f},
    {0.977195858f, 0.601106596f, -0.315914926f, 0.298590707f},
    {-0.70477777f, -0.480074599f, 0.365910702f, 0.21604815f},
    {0.10829161f, 0.0185789349f, -0.957123836f, 0.577277581f},
    {-0.129508973f, 0.213600396f, 0.526566165f, -1.46866443f},
  },
  // Monotone Hermite through five DRIVE settings, relative to the
  // low-frequency feedback leg resistance. U1A also passes the input.
  .drive = {
    {-0.190121198f, 1.3559196f, 4.81692696f, 0.878783648f},
    {4.29163859f, -2.93571899f, 6.95840255f, 6.861509f},
    {-39.9067565f, 69.474627f, 13.9618803f, 15.1758311f},
    {-1.98431908f, -4.38592877f, 33.1908648f, 58.705582f},
  },
  // Q13 stock / untrimmed MOD RMS, DRIVE 0..100. Measured offline with
  // tests/gain_staging.py stimulus(), SPECTRUM and VOLUME 50, DRY MIX 0.
  .trim = {
    26085, 26206, 26715, 27449, 28340, 29317, 30309, 31262, 32149, 32962,
    33697, 34358, 34950, 35478, 35947, 36364, 36735, 37066, 37363, 37630,
    37871, 38089, 38287, 38469, 38635, 38787, 38925, 39048, 39160, 39261,
    39355, 39442, 39524, 39602, 39676, 39747, 39816, 39883, 39948, 40012,
    40075, 40138, 40199, 40260, 40320, 40380, 40439, 40497, 40555, 40611,
    40667, 40730, 40806, 40887, 40971, 41054, 41133, 41207, 41276, 41339,
    41397, 41449, 41496, 41539, 41577, 41612, 41643, 41671, 41696, 41719,
    41739, 41757, 41773, 41787, 41800, 41810, 41820, 41829, 41838, 41846,
    41854, 41861, 41868, 41875, 41882, 41888, 41894, 41899, 41904, 41909,
    41914, 41919, 41923, 41927, 41931, 41935, 41939, 41942, 41945, 41948,
    41951,
  },
};

INLINE unsigned approach(unsigned now, unsigned target)
{
    return now < target ? now+1 : now > target ? now-1 : now;
}

// Keep the infrequent control updates out of the audio loop. SPECTRUM
// and DRIVE can share changes in makeup, but their filters are independent.
static __attribute__((noinline)) void configure(Natural *fx, const uint8_t *p, unsigned ready)
{
    const Curves *table=odr_table();
    Controls *c=&fx->c;
    if (!ready || fx->drive!=p[0]) {
        unsigned drive=ready ? approach(fx->drive,p[0]) : p[0];
        fx->drive=drive;
        unsigned seg=(drive>=25)+(drive>=50)+(drive>=75);
        float g=cubic(table->drive[seg], drive*.04f-seg);
        float rcRatio=.0374248143f*g;
        fx->off = (Feedback){g, 1.f/(1.f+rcRatio), .235115223f+.259523291f/g};
        // Same wiper law. Only the rheostat doubles, R14 remains at 1.8 kOhm.
        // Increase the v1 RC term by delta R * C14 / dt (120 pF, 96 kHz).
        float start=table->drive[0][3];
        float w=(g-start)/(cubic(table->drive[3],1.f)-start);
        float r250=1.8f+250.f*w, r500=1.8f+500.f*w;
        float gm=g*(r500/r250);
        rcRatio+=(r500-r250)*(.120f*.096f);
        fx->on = (Feedback){gm, 1.f/(1.f+rcRatio), .235115223f+.259523291f/gm};
        c->trim = table->trim[drive>100 ? 100 : drive]*(1.f/8192.f);
        // The clean end has more headroom. Move the operating point without
        // changing small-signal gain. Residual loading is strongest at low S.
        c->input = 1.f-.396264056f/(1.f+.15f*g*g);
    }
    if (!ready || fx->spectrum!=p[1]) {
        fx->spectrum=ready ? approach(fx->spectrum,p[1]) : p[1];
        // Fixed modes of R21..R35 / Q2. Only their contributions move.
        float s=(fx->spectrum-50.f)*.02f;
        if (s < -.7f) s = -.7f+(s+.7f)/(1.f-4.f*(s+.7f));
        for (unsigned i=0; i<10; ++i) c->eq[i]=cubic(table->eq[i],s);
    }
    float clean = fx->drive < 25 ? 1.f-.04f*fx->drive : 0.f;
    float dark = fx->spectrum < 60 ? (60.f-fx->spectrum)/45.f : 0.f;
    c->makeup = (1.f+clean*clean*(.195f*dark*dark-.037f))/c->input;
}

// Trapezoidal RC companion. State is the reflected voltage.
INLINE float rc(float *state, float x, float k)
{
    float d = k*(x-*state);
    float y = *state+d;
    *state = y+d;
    return y;
}

// Bounded-cost inverse for a loaded antiparallel pair. Quadratic turn-on
// blends into a rational drop with a finite series resistance. All in volts.
INLINE float pair(float x, float threshold, float onset, float width, float loss)
{
    float a = __builtin_fabsf(x)-threshold;
    if (a <= -onset) return x;
    if (a < onset) a = (a+onset)*(a+onset)*(.25f/onset);
    float drop = loss*a*a/(a+width);
    return x < 0.f ? x+drop : x-drop;
}

// 1+1 BKC 1N34A, Dempwolf DAGA 2018 Eq. 9, as in TOMMY OD and EXPANDORA.
// G*(|u|-v)=18.0174*v^2.6429896. The R20/C21 shunt sees G=1/(12*.317857354)
// mS, giving scale=(G/18.0174)^(1/1.6429896). Neither branch has a bias.
INLINE float germanium(float u)
{
    const float scale=.076181925f;
    float x=__builtin_fabsf(u)*(1.f/scale);
    float a,b;
    if (x<.5f) {
        a=1.f+x*(58.4086047f+x*(154.896746f+x*43.3779783f));
        b=1.f+x*(58.4180394f+x*(160.944216f+x*167.082282f));
        return u*(a/b);
    }
    if (x<8.f) {
        a=-.0196816256f+x*(1.18170989f+x*(.505749515f+x*.0199052245f));
        b=1.f+x*(1.33476447f+x*(.209063096f+x*.00252465268f));
    } else if (x<160.f) {
        a=.479353286f+x*(.454952447f+x*(.0209197781f+x*.0000905920622f));
        b=1.f+x*(.194268168f+x*(.00363834093f+x*.00000506516346f));
    } else {
        a=2.50478849f+x*(.068409045f+x*(.000128808925f+x*2.31950531e-8f));
        b=1.f+x*(.00835343052f+x*(6.67551820e-6f+x*3.88356691e-10f));
    }
    return (u<0.f ? -scale : scale)*(a/b);
}

INLINE float clip(ClipState *z, const Feedback *c, float v, float demand, unsigned ge)
{
    // D1/D2 stay silicon. Only the R20/C21 shunt changes diode material.
    float u = z->feedback+c->pole*(c->gain*demand-z->feedback);
    z->feedback = pair(u,c->knee,.186948112f,.333135067f,.991633057f);
    float a = v+z->feedback-z->charge;
    u = z->shunt+.317857354f*(a-z->shunt);
    z->shunt = ge ? germanium(u)
                  : pair(u,u < 0.f ? .438940609f : .477741161f,.273367523f,.379116534f,.909769978f);
    z->charge += .000471268585f*(a-.869422447f*z->shunt);
    return z->shunt;
}

INLINE float step(Natural *s, float v, float blend)
{
    Memory *z=&s->z;
    const Controls *c=&s->c;

#ifdef __PI32V2__
    // Prevent the PI32 compiler from copying filter states to stack slots
    // around every block. This compiler barrier emits no instructions.
    __asm__ volatile("" ::: "memory");
#endif
    // C10/R10/R11/C11 input and the parallel 1k5/2u2 and 820R/82n legs.
    v = rc(&z->inputLP, v-rc(&z->coupling,v,.00533370566f), .137653105f);
    float demand = (v-rc(&z->low,v,.00157204229f))
                 + 1.61307351f*(v-rc(&z->high,v,.0609155689f));
    // Scale only the wet output, outside capacitor updates. Mix before
    // the shared linear filters so a mode edit cannot amplify their tails.
    float stock=0.f;
    if (blend<1.f) {
        stock=clip(&s->stock,&s->off,v,demand,0);
        if (blend==0.f) return stock;
    }
    float mod=clip(&s->mod,&s->on,v,demand,1)*c->trim;
    return stock+blend*(mod-stock);
}

INLINE float spectrum_out(Memory *z, const Controls *c, float x)
{
    z->dc += .00117740356f*(x-z->dc);
    z->a += .747020491f*(x-z->dc-z->a);
    z->b += .466511909f*(z->a-z->b);
    z->c += .306857132f*(z->b-z->c);
    z->h += .128417434f*(z->c-z->h);
    // Damped gyrator mode near 600 Hz, alongside both RC branches.
    const float k = .0785196315f;
    z->band = (1.f-.75f*k)*z->band+k*(z->h-z->g);
    z->g += k*z->band;
    z->l += .0572035396f*(z->h-z->l);
    z->m += .0245642081f*(z->l-z->m);
    z->n += .0104173353f*(z->m-z->n);
    z->o += .00587317133f*(z->n-z->o);
    return c->eq[0]*z->a+c->eq[1]*z->b+c->eq[2]*z->c+c->eq[3]*z->h+c->eq[4]*z->g+c->eq[5]*z->band
         + c->eq[6]*z->l+c->eq[7]*z->m+c->eq[8]*z->n+c->eq[9]*z->o;
}

INLINE void prime(ClipState *dst, const ClipState *src)
{
    dst->feedback=src->feedback;
    dst->charge=src->charge;
    dst->shunt=src->shunt;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Natural *s = state;
    Memory *z = &s->z;
    Controls *c = &s->c;
    unsigned ready = s->phase[0]!=0;
    float target[3];
    unsigned active=(s->phase[0]|s->phase[1]|s->phase[2])>1;
    if (!ready || active || s->knob[0]!=p[2] || s->knob[1]!=p[3] || s->knob[2]!=p[4]) {
        // Wake a dormant path with the active path's capacitor history.
        if (p[4] && s->ramp[2].gain==0.f) prime(&s->mod,&s->stock);
        else if (!p[4] && s->ramp[2].gain==1.f) prime(&s->stock,&s->mod);
        // Match the Tommy taper. Only the wet path receives the MOD trim.
        float vol=.01f*p[2];
        target[0]=vol*vol*(.0732508f+2.2727028f*vol);
        target[1]=.01f*p[3];
        target[2]=p[4] ? 1.f : 0.f;
        for (unsigned j=0; j<3; ++j) {
            if (!ready) {
                s->ramp[j].gain=target[j];
                s->phase[j]=1;
            } else if (p[2+j]!=s->knob[j]) {
                s->ramp[j].step=(target[j]-s->ramp[j].gain)*(1.f/64.f);
                s->phase[j]=65;
            }
            s->knob[j]=p[2+j];
        }
        active=ready;
    }
    while (frames) {
        if (!ready || p[0]!=s->drive || p[1]!=s->spectrum) {
            configure(s,p,ready);
            ready = 1;
        }
        // A slewing control takes one step per eight frames at either DMA.
        unsigned block = frames > 8 ? 8 : frames;
        frames -= block;
        for (; block; --block, pcm+=2) {
            // Causal 2x interpolation and decimation, no look-ahead or dry delay.
            float x = llfx_pcm_to_volts(llfx_mono(pcm))*c->input;
            float v = .5f*(z->previous+x), half = 0.f, full = 0.f;
            z->previous = x;
            if (active) {
                for (unsigned j=0; j<3; ++j) {
                    if (s->phase[j]>1)
                        s->ramp[j].gain=--s->phase[j]==1 ? target[j] : s->ramp[j].gain+s->ramp[j].step;
                }
            }
            // Both paths run only during a 64-frame MOD crossfade.
            float blend = s->ramp[2].gain;
            for (unsigned j=0; j<2; ++j) {
                half = full;
                full = step(s,v,blend);
                v = x;
            }
            float y = spectrum_out(z,c,full+.249369429f*(half-full));
            int32_t wet = llfx_volts_to_pcm((y*c->makeup)*s->ramp[0].gain);
            float dry = s->ramp[1].gain;
            if (dry == 0.f) {
                pcm[0] = pcm[1] = wet;
                continue;
            }
            pcm[0] = llfx_audio_sample(wet+dry*pcm[0]);
            pcm[1] = llfx_audio_sample(wet+dry*pcm[1]);
        }
    }
}
