// SPDX-License-Identifier: GPL-3.0-only
// Darabundit, Wedelich & Bischoff, DAFx-19, Fig. 4 and Table 1 (CC BY 3.0).
// The conductance law and transient response are parametric estimates. See tests/optical_vibe.py.
#include "dsp.h"

enum { SPEED_A, INTENSITY, MODE, VOLUME, BIAS, STEREO, SPEED_B, RAMP,
       DIV_A, DIV_B, SYNC, LATCH };
#ifndef VIBE_TICK
#define VIBE_TICK 16
#endif
enum { TICK=VIBE_TICK, FADE=256 };

typedef struct {
    uint8_t selected, presses, cancel, bound, seen;
    uint8_t reserved[LLFX_RETAINED_STATE_BYTES-5];
} Gesture;

typedef struct {
    float exposure, pole, increment, memory;
} Cell;

typedef struct {
    float lamp;
    Cell cells[4];
} Path;

typedef struct {
    Gesture gesture;
    Path left, right;
    uint32_t phase, phase_step;
    float hz, target, rate_step;
    float depth, bias, width, offset, stereo_mix;
    float dry, wet, dry_target, wet_target;
    unsigned ramp_left, tick, initialized, right_active;
    uint32_t keys[3], tempo;
} Vibe;
_Static_assert(sizeof(Vibe)==240, "manifest state size");

INLINE unsigned bounded(unsigned x,unsigned hi) { return x<hi ? x : hi; }
INLINE float unit(float x) { return x<0.f ? 0.f : x>1.f ? 1.f : x; }
INLINE uint32_t word(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}

INLINE float speed_hz(unsigned value)
{
    return value<=40 ? .1f+.02f*value : .9f+.1f*(bounded(value,131)-40);
}

INLINE float beat_hz(unsigned index,unsigned bpm)
{
    unsigned kind=bounded(index,17)/6;
    unsigned power=1u<<(bounded(index,17)-6*kind);
    return bpm*power*(kind==0 ? 1.f/240 : kind==1 ? 1.f/160 : 1.f/360);
}

INLINE void configure(Vibe *v,const uint8_t *p,unsigned first)
{
    Gesture *g=&v->gesture;
    uint8_t presses=llfx_foot_presses(p,LLFX_FOOT_UP);
    unsigned toggle=!first && g->seen && p[LATCH] && g->bound &&
                    g->cancel==p[LLFX_HOLD_CANCEL] && ((uint8_t)(presses-g->presses)&1u);
    g->selected^=toggle;
    g->presses=presses; g->cancel=p[LLFX_HOLD_CANCEL]; g->bound=p[LATCH]; g->seen=1;
    unsigned bpm=llfx_master_bpm(p);
    if(bpm<LLFX_MIN_BPM || bpm>LLFX_MAX_BPM) bpm=LLFX_DEFAULT_BPM;
    uint32_t a=word(p), b=word(p+4), c=word(p+8);
    if(!first && !toggle && a==v->keys[0] && b==v->keys[1] && c==v->keys[2] && bpm==v->tempo) return;
    v->keys[0]=a; v->keys[1]=b; v->keys[2]=c; v->tempo=bpm;
    float target=p[SYNC] ? beat_hz(p[g->selected ? DIV_B : DIV_A],bpm)
                         : speed_hz(p[g->selected ? SPEED_B : SPEED_A]);
    if(first || target!=v->target || (v->ramp_left && !p[RAMP])) {
        unsigned ramp=bounded(p[RAMP],100);
        // SDK quadratic milliseconds round to nearest even; odd squares end in 1 mod 8.
        unsigned ms=ramp*ramp/2;
        v->ramp_left=first ? 0 : 48u*ms;
        v->target=target;
        if(!v->ramp_left) {
            v->hz=target;
            v->phase_step=(uint32_t)(target*(4294967296.f/48000.f)+.5f);
        }
        else v->rate_step=(target-v->hz)/v->ramp_left;
    }
    v->depth=.01f*bounded(p[INTENSITY],100);
    // Curvature in the lamp driver moves its operating point with excitation.
    v->bias=.25f+.005f*bounded(p[BIAS],100)+.45f*v->depth*(1.f-v->depth);
    v->width=.005f*bounded(p[STEREO],100);
    float gain=exp2_control(((int)bounded(p[VOLUME],24)-12)*.166096405f);
    v->dry_target=p[MODE] ? 0.f : .5f*gain;
    v->wet_target=(p[MODE] ? .64f : .5f)*gain;
}

// Ohms, farads. With Zc=1/sCp, Ze=R6+Rldr+1/sCdc, the output is
// (alpha*Zc-beta*Ze)/(Zc+Ze). The BLT of its single low-pass pole
// uses g=1/(1+2*Fs*(R6+Rldr)*Cseries), with a trapezoidal integrator.
INLINE void cell_target(Cell *c,float lamp,float dt,int first,float cp,
                        float bright,float nominal,float dark,float response)
{
    if(first) c->exposure=lamp;
    else {
        float tau=response*(lamp>c->exposure ? .012f : .050f)/(1.f+2.f*lamp);
        c->exposure+=(lamp-c->exposure)*(dt/(dt+tau));
    }
    // Normalized cubic conductance with exact dark, nominal (L=.25) and bright anchors.
    float full=dark/bright-1.f;
    float linear=((dark/nominal-1.f)-full/64.f)*(64.f/15.f);
    float e=c->exposure;
    float r=dark/(1.f+e*(linear+(full-linear)*e*e));
    float capacitance=cp/(1.f+cp/1.e-6f);
    float pole=1.f/(1.f+96000.f*capacitance*(4700.f+r));
    if(first) { c->pole=pole; c->memory=0.f; }
    c->increment=(pole-c->pole)*(1.f/TICK);
}

INLINE void shine(Path *s,float phase,float bias,float depth,int first)
{
    float y=lfo_sin(phase);
    float abs_y=y<0.f ? -y : y;
    y+=.225f*(y*abs_y-y);
    float drive=unit(bias+.56f*depth*y);
    float power=drive*drive;
    float dt=TICK/48000.f;
    if(first) s->lamp=power;
    else s->lamp+=(power-s->lamp)*(dt/(dt+.020f));
    cell_target(s->cells,s->lamp,dt,first,15.e-9f,12700,405000,2790000,1.f);
    cell_target(s->cells+1,s->lamp,dt,first,220.e-9f,6860,233000,2590000,.94f);
    cell_target(s->cells+2,s->lamp,dt,first,470.e-12f,7690,290000,3320000,1.08f);
    cell_target(s->cells+3,s->lamp,dt,first,4.7e-9f,6220,240000,4160000,1.04f);
}

INLINE float section(Cell *c,float x,float cp,float alpha,float beta)
{
    c->pole+=c->increment;
    float d=c->pole*(x-c->memory);
    float low=c->memory+d;
    c->memory=low+d;
    return ((alpha+beta)/(1.f+cp/1.e-6f))*low-beta*x;
}

INLINE float cascade(Path *s,float x)
{
    x=section(s->cells,x,15.e-9f,1.01f,1.11f);
    x=section(s->cells+1,x,220.e-9f,.98f,1.09f);
    x=section(s->cells+2,x,470.e-12f,.97f,1.10f);
    return section(s->cells+3,x,4.7e-9f,.95f,1.09f);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Vibe *v=state;
    unsigned first=!v->initialized || p[LLFX_RESET];
    configure(v,p,first);
    if(first) {
        v->phase=0; v->tick=TICK; v->initialized=1;
        v->offset=v->width; v->right_active=v->width>0.f;
        v->stereo_mix=(float)v->right_active;
        v->dry=v->dry_target; v->wet=v->wet_target;
        shine(&v->left,0.f,v->bias,v->depth,1);
        if(v->right_active) shine(&v->right,v->offset,v->bias,v->depth,1);
    }
    if(v->width>0.f && !v->right_active) {
        v->right.lamp=v->left.lamp;
        for(unsigned j=0;j<4;++j) {
            Cell *r=&v->right.cells[j], *l=&v->left.cells[j];
            r->memory=l->memory; r->pole=l->pole;
            r->increment=l->increment; r->exposure=l->exposure;
        }
        v->right_active=1; v->offset=0.f;
    }
    for(unsigned i=0;i<frames;++i) {
        if(!v->tick) {
            float phase=(float)(v->phase>>8)*(1.f/16777216.f);
            shine(&v->left,phase,v->bias,v->depth,0);
            if(v->right_active) {
                v->offset+=(v->width-v->offset)*(TICK/(480.f+TICK));
                shine(&v->right,wrap1(phase+v->offset),v->bias,v->depth,0);
            }
            v->tick=TICK;
        }
        --v->tick;
        if(v->ramp_left) {
            v->hz=v->target-(--v->ramp_left)*v->rate_step;
            v->phase_step=(uint32_t)(v->hz*(4294967296.f/48000.f)+.5f);
        }
        v->phase+=v->phase_step;
        v->dry+=(v->dry_target-v->dry)*.012f;
        v->wet+=(v->wet_target-v->wet)*.012f;
        float mid=(float)llfx_mono(pcm+2*i);
        if(v->right_active) {
            float mix=unit(v->stereo_mix+(v->width>0.f ? 1.f/FADE : -1.f/FADE));
            v->stereo_mix=mix;
            float l=mid+mix*(pcm[2*i]-mid), r=mid+mix*(pcm[2*i+1]-mid);
            float left=v->dry*l+v->wet*cascade(&v->left,l);
            float right=v->dry*r+v->wet*cascade(&v->right,r);
            pcm[2*i]=pcm24(left); pcm[2*i+1]=pcm24(left+mix*(right-left));
            if(mix==0.f) v->right_active=0;
        } else {
            int32_t out=pcm24(v->dry*mid+v->wet*cascade(&v->left,mid));
            pcm[2*i]=pcm[2*i+1]=out;
        }
    }
}
