// SPDX-License-Identifier: GPL-3.0-or-later
// Ampere Distortion v4. Voltages below are excursions from DC bias.
// Resistance in kOhm, current in mA; a BE capacitor companion is dt/C.
#include "../../../../modules/pedal-effects/input-rolloff.h"
#define RCAP(nF) (1.e6f/(48000.f*(nF)))
#define INPUT_VOLTS 1.99526231f // +6 dB before the first transistor
#define OUTPUT_COUNTS (8388608.f*.4f*.501187234f) // -6 dB wet trim
#define BASE_KNEE .028f
#define SAT_BASE_R .55f

typedef struct {
    float c3,c2,c13,c8,c1,c5,c12;
    float branch_r,cap_share,upper_g,feed_g,source_r,feed_ratio;
    float load_ratio,tone_r,tone_g;
    unsigned config;
    float roll_pole, rolled;
} Ampere;
_Static_assert(sizeof(Ampere)==76,"state size");

// Emitter-degenerated common-emitter gain with separate cutoff and saturation
// rails. Half the available swing stays linear before the collector knee.
INLINE float bjt(float x,float up,float down)
{
    float room=x>0.f ? up : down;
    float excess=__builtin_fabsf(x)-.5f*room;
    if (excess<=0.f) return x;
    float v=room-(.25f*room*room)/(.5f*room+excess);
    return x>0.f ? v : -v;
}

INLINE void configure(Ampere *s,const uint8_t *p)
{
    // BASS rheostat bridges C13 + upper GAIN segment. R11 is below
    // the lower GAIN segment, so minimum gain retains a finite signal.
    float bass=(100-p[1])*5.f, upper=100-p[0], lower=10.f+p[0];
    float series=upper+RCAP(2.2f);
    s->upper_g=1.f/series;
    s->cap_share=bass/(bass+series);
    s->branch_r=series*s->cap_share;
    s->feed_g=1.f/(10.f+RCAP(22.f)+s->branch_r);
    s->source_r=1.f/(s->feed_g+1.f/lower);
    s->feed_ratio=s->source_r*s->feed_g;
    // R6 || R7 || beta*(R12+re), nominal beta 500.
    float load=1.f/(1.f/470.f+1.f/100.f+1.f/2400.f);
    float top=10.f+RCAP(100.f)+100-p[2];
    s->load_ratio=load/(load+top);
    s->tone_r=top*s->load_ratio;
    s->tone_g=1.f/(s->tone_r+p[2]+RCAP(10.f));
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Ampere *s=state;
    unsigned key=1u+p[0]+(p[1]<<8)+(p[2]<<16)+((unsigned)p[6]<<24);
    if (key!=s->config) { configure(s,p); s->roll_pole=input_rolloff_pole(p[6]); s->config=key; }
    // Opposing headroom changes on the D2 feedback and T1 saturation branches.
    // Zero offset reproduces the v1 characteristic on both halves.
    float skew=((int)p[5]-50)*.013f;
    float diode_swing=.29f*(1.f+skew), saturation=1.25f*(1.f-skew);
    float volume=p[3]*.01f*OUTPUT_COUNTS, dry=p[4]*.01f;
    for (unsigned i=0;i<frames;++i,pcm+=2) {
        float x=llfx_mono(pcm)*(INPUT_VOLTS/8388608.f);
        x+=s->roll_pole*(s->rolled-x);
        s->rolled=x;
        // R3 collector feedback appears at the base as R3/(1+|Av|).
        // Together with R4 and R5 this gives roughly 370k at C3.
        float base=x-s->c3;
        s->c3+=.00120f*base;
        float t2=bjt(-1.37f*base,3.16f,3.36f);

        float feed=t2-s->c2-s->cap_share*s->c13;
        float open=s->feed_ratio*feed;
        float r=s->source_r+RCAP(22.f), u=open-s->c8;
        // T1 collector idles near Vbe(Darlington)+Vf(D2), about 1.45 V.
        // On the negative half-cycle the collector sources base-port current
        // via D2. On the positive half D2 opens and base charge rises at saturation.
        float current,collector;
        if (u<0.f) {
            current=u/(r+.15f);
            float diode=-current;
            collector=.15f*current+diode_swing*diode/(.00025f+diode);
            // Once R2 has supplied the entire quiescent collector current,
            // additional base sink current pulls its collector down through R2.
            if (diode>.3775f) {
                current=(u-20.f*.3775f)/(r+20.f);
                collector=diode_swing+20.f*(current+.3775f);
            }
        } else {
            current=u<=BASE_KNEE*(1.f+r/1200.f) ? u/(r+1200.f) :
                    (u-BASE_KNEE+SAT_BASE_R*BASE_KNEE/1200.f)/(r+SAT_BASE_R);
            float vb=u-r*current;
            collector=bjt(-140.f*vb,7.55f,saturation);
        }
        s->c8+=RCAP(22.f)*current;
        float wiper=open-s->source_r*current;
        float i2=s->feed_g*(feed-wiper);
        s->c2+=RCAP(22.f)*i2;
        float across=s->branch_r*i2+s->cap_share*s->c13;
        s->c13+=RCAP(2.2f)*s->upper_g*(across-s->c13);

        // C1, both TONE pot segments, shunt C5 and T3 base load.
        float source=collector-s->c1;
        float unloaded=s->load_ratio*source;
        float i5=s->tone_g*(unloaded-s->c5);
        float tone=unloaded-s->tone_r*i5;
        s->c5+=RCAP(10.f)*i5;
        s->c1+=RCAP(100.f)*(i5+tone*(1.f/470.f+1.f/100.f+1.f/2400.f));
        float t3=bjt(-2.06f*tone,1.95f,5.9f);
        float ac=t3-s->c12;
        s->c12+=.00018936f*ac; // C12, 10k collector + 100k volume pot
        // Three inversions: align wet at the summing node. LLFX stores
        // int32 samples, allowing the untrimmed sum to exceed 24-bit unity.
        float wet=-ac*(100.f/110.f)*volume;
        pcm[0]=(int32_t)(wet+dry*pcm[0]);
        pcm[1]=(int32_t)(wet+dry*pcm[1]);
    }
}
