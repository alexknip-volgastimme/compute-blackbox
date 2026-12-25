// SPDX-License-Identifier: GPL-3.0-only
// Alex Knip Chorus BBD. One continuous 48 kHz mono history, one feedback source.
#include "dsp.h"
#include "calibration.h"
#include "volume.h"

enum { LINE=5120, TICK=32 };
typedef struct {
    float lag, step, dark, shade;
    Filter lp[3];
} Tap;
typedef struct { float last, boost, inverse; } Emphasis;
typedef struct {
    int16_t ring[LINE];                 // 8192 units/V, +/-4 V
    unsigned write, age, tick, running;
    Tap left, right;
    LlfxVolume volume;
    Emphasis input, bbd;
    float phase, manual, depth, width, rate, stereo;
    float dryDC, wetDC, loopLow;
    float mix, feedback, flanger, saturation, clean;
} Chorus;
_Static_assert(sizeof(Chorus)==10432, "check manifest");

INLINE float clip(float x,float low,float high)
{
    return x<low ? low : x>high ? high : x;
}
INLINE float unit(float x) { return clip(x,0.f,1.f); }
INLINE float blend(float a,float b,float w) { return a+(b-a)*w; }
INLINE float approach(float a,float b,float step)
{
    return a<b-step ? a+step : a>b+step ? a-step : b;
}

// Piecewise fit to A03-A11. Separate cubic/quartic arcs around the trough.
// p=0 denotes the longest delay. The full-depth slow cycle is sharply curved.
typedef struct { float base, span, trough, curve, fast, longest; } Motion;
INLINE Motion motion(float ms,float depth,float hz)
{
    float lo,span;
    if(depth<=.1f) {
        lo=.24f*depth; span=.211f*depth;
    } else if(depth<.25f) {
        lo=.024f+.63f*(depth-.1f); span=.0211f+.65f*(depth-.1f);
    } else if(depth<=.5f) {
        lo=.1185f+.122f*(depth-.25f); span=.1186f+.187f*(depth-.25f);
    } else if(depth<=.75f) {
        lo=.149f+.196f*(depth-.5f); span=.16535f+.448f*(depth-.5f);
    } else {
        float x=4.f*(depth-.75f);
        lo=.198f+.068f*x; span=.27735f+x*(.45f+.709f*x);
    }
    // Range endpoints B02/B03, B14 and the B15 clock reconstruction.
    float full=unit(4.f*(depth-.75f));
    float shortEnd=unit((5.54f-ms)*.70f);
    float longEnd=unit((ms-19.f)*.0615f);
    float shoulder=unit((ms-9.09f)*.15267f)*unit((19.f-ms)*.29762f);
    float mid=unit(depth*2.f)*(1.f-full);
    float extent=1.f+mid*(.51f*longEnd-.17f*unit((9.f-ms)*.26f))
        +full*(-.633f*shortEnd+.19f*shoulder-.105f*unit((ms-9.09f)*.101f)
               +.185f*longEnd);
    float fast=unit((hz-1.11f)*.1806f);
    float reduction=(.016f-unit((hz-.666f)*5.13f)*.016f
                     -.065f*unit((hz-.861f)*4.0f)-.655f*fast);
    float shrink=1.f+reduction*(1.09f-.09f*full);
    float unscaled=span*extent;
    lo-=full*(.123f*shortEnd+.032f*shoulder+.029f*longEnd)+mid*.038f*longEnd;
    lo+=unscaled*(1.f-shrink)*(.48f-.28f*full);
    // Native sync can exceed the physical Rate limit. Preserve excursion
    // speed and the cycle centre beyond the last measured rate.
    if(hz>6.65f) {
        float limited=shrink*(6.65f/hz);
        lo+=.45f*unscaled*(shrink-limited);
        shrink=limited;
    }
    float curve=full*(1.f-.8f*shortEnd-.19f*shoulder);
    float longest=full*longEnd*(1.f-fast);
    return (Motion){ms*48.f*(1.f+lo)-6.f,ms*48.f*unscaled*shrink,
                    .523f+(.032f*curve-.018f*shoulder*full)*(1.f-fast)-.037f*longest,
                    curve,fast,longest};
}
INLINE float trajectory(Motion m,float phase)
{
    if(m.span==0.f) return m.base;
    float x,a,b,c;
    float k=m.curve, f=m.fast;
    if(phase<m.trough) {
        x=1.f-phase/m.trough;
        a=blend(.109f-1.239f*k,-.049f,f);
        b=blend(.483f-.836f*k,1.057f,f);
        c=blend(-.394f+1.22f*k,-1.397f,f);
        a+=.47f*m.longest; b+=.191f*m.longest; c-=1.628f*m.longest;
    } else {
        x=(phase-m.trough)/(1.f-m.trough);
        a=blend(-.182f-.9f*k,.217f,f);
        b=blend(.536f-.791f*k,.808f,f);
        c=blend(-1.191f+.739f*k,-4.447f,f);
        a+=.682f*m.longest; b+=.332f*m.longest; c-=.644f*m.longest;
    }
    float u=x*(1.f-x);
    return m.base+m.span*unit(x+u*(a+b*(2.f*x-1.f)+c*u));
}
INLINE void glide(Tap *t,float next)
{
    t->step=(next-t->lag)*(1.f/TICK);
    // Fit reconstruction loss to the measured 9, 19, 28 and 35 ms cutoffs.
    float extra=clip((next+6.f)/48.f-9.f,0.f,26.f);
    t->shade=.966f*extra/(extra+10.85f);
}
INLINE void update(Chorus *s,const uint8_t *p,unsigned cold)
{
    float manual=p[2]*.01f;
    float ms=.2f+manual*(.5f+34.56f*manual);
    float hz=clip((p[10] ? llfx_tempo_hz(llfx_master_bpm(p),llfx_bits(p,88,5)) : .5f*exp2_control(.0373335434f*p[0])),.01f,50.f);
    // Factor the conversion so multiples of ten reproduce v1 float values.
    float depth=.1f*(.1f*p[1]), width=p[1] ? .05f*(.1f*p[6]) : 0.f;
    float oldWidth=s->width;
    s->manual=cold ? ms : approach(s->manual,ms,.12f);
    s->rate=cold ? hz : approach(s->rate,hz,.08f);
    s->depth=cold ? depth : approach(s->depth,depth,.006f);
    // Give the second head its own fade. Do not zip back through a long
    // delay, or drop the last block of a glide, when switching to mono.
    if(cold) s->stereo=width>0.f;
    if(width>0.f) s->width=s->stereo>0.f && !cold ? approach(oldWidth,width,.004f) : width;
    else if(!s->stereo) s->width=0.f;
    Motion m=motion(s->manual,s->depth,s->rate);
    if(!s->stereo && s->width>0.f) {
        s->right.lag=trajectory(m,wrap1(s->phase+s->width));
        s->right.dark=s->left.dark;
        for(unsigned j=0;j<3;j++) {
            s->right.lp[j].z1=s->left.lp[j].z1;
            s->right.lp[j].z2=s->left.lp[j].z2;
        }
    }
    if(cold) {
        s->left.lag=trajectory(m,0.f);
        s->right.lag=trajectory(m,s->width);
    }
    s->phase=wrap1(s->phase+s->rate*(TICK/48000.f));
    glide(&s->left,trajectory(m,s->phase));
    if(s->width>0.f) glide(&s->right,trajectory(m,wrap1(s->phase+s->width)));
    s->tick=TICK;
}

// Return zero for locations predating reset without clearing 10 KiB in the IRQ.
INLINE float past(Chorus *s,unsigned n)
{
    if(n>s->age) return 0.f;
    unsigned at=s->write>=n ? s->write-n : s->write+LINE-n;
    return s->ring[at]*(1.f/8192.f);
}
INLINE float read_tap(Chorus *s,Tap *t)
{
    float lag=clip(t->lag,2.f,LINE-2.f);
    t->lag+=t->step;
    unsigned n=(unsigned)lag;
    float x=lag-n;
    float a=past(s,n-1),b=past(s,n),c=past(s,n+1),d=past(s,n+2);
    float p=.5f*(c-a),q=.5f*(d-a)+1.5f*(b-c);
    return ((q*x+c-b-p-q)*x+p)*x+b;
}
INLINE float color(Tap *t,float x)
{
    // Sixth-order Butterworth, 4.9 kHz. Unity at DC before the coupling caps.
    x=filter(t->lp,(Poles){.062976584f,-1.01557124f,.26747758f},x,2.f);
    x=filter(t->lp+1,(Poles){.069829621f,-1.12608449f,.40540298f},x,2.f);
    x=filter(t->lp+2,(Poles){.086047904f,-1.38762333f,.73181494f},x,2.f);
    return t->dark=x+t->shade*(t->dark-x);
}

// Matched pre/de-emphasis around just the nonlinear residual. Volt thresholds
// come from the A01 direct and A02 post-tone windows, not the UCX FS value.
INLINE float residual(Emphasis *e,float x,float g,float pole,float inverse,
                      float negative,float positive,float softness,float skew)
{
    e->boost=g*(x-e->last)+pole*e->boost;
    e->last=x;
    float v=x+e->boost;
    float a=v+skew*v*clip(v,-2.f,2.f);
    float d=a-clip(a,-negative,positive);
    float delta=a-v;
    if(d!=0.f) delta-=d*(__builtin_fabsf(d)/(softness+__builtin_fabsf(d)));
    float out=inverse*delta+e->inverse;
    e->inverse=inverse*((g+pole)*out-pole*delta);
    return out;
}
INLINE void reset_tap(Tap *t)
{
    for(unsigned j=0;j<3;j++) t->lp[j].z1=t->lp[j].z2=0.f;
    t->lag=t->step=t->dark=0.f;
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Chorus *s=state;
    float mix=.01f*p[3], knob=.1f*(.1f*p[4]), mode=p[7], sat=.1f*p[8], clean=p[9];
    // Map the upper part of the pedal pot over a wider travel.
    float fb=knob*(1.35f-.39f*knob);
    unsigned cold=!s->running || p[LLFX_RESET];
    if(cold) {
        s->write=s->age=s->tick=0; s->running=1; s->phase=s->width=0.f;
        s->dryDC=s->wetDC=s->loopLow=0.f;
        s->input.last=s->input.boost=s->input.inverse=0.f;
        s->bbd.last=s->bbd.boost=s->bbd.inverse=0.f;
        reset_tap(&s->left); reset_tap(&s->right);
        s->mix=mix; s->feedback=fb; s->flanger=mode; s->saturation=sat; s->clean=clean;
        s->volume.phase=0;
    }
    llfx_volume_set(&s->volume,p[5]);
    for(unsigned i=0;i<frames;i++,pcm+=2) {
        if(!s->tick) { update(s,p,cold); cold=0; }
        --s->tick;
        float input=llfx_pcm_to_volts(llfx_mono(pcm));
        float dry=input, send=input;
        if(sat!=0.f || s->saturation!=0.f) {
            float amount=s->saturation=approach(s->saturation,sat,1.f/256);
            float a=residual(&s->input,input,8.378f,.8688f,.1066325f,6.97f,4.807f,.287f,0.f);
            dry+=amount*(a+.0231f*input*clip(input,-2.f,2.f));
            float b=residual(&s->bbd,dry,5.727f,.71815f,.1486547f,.7614f,1.4772f,.01f,.009f);
            send=dry+amount*b;
            if(!amount) {
                s->input.last=s->input.boost=s->input.inverse=0.f;
                s->bbd.last=s->bbd.boost=s->bbd.inverse=0.f;
            }
        }
        s->dryDC+=.013f*(dry-s->dryDC);
        s->wetDC+=.012f*(send-s->wetDC);
        float raw=read_tap(s,&s->left);
        float left=color(&s->left,raw), right=left;
        if(s->width>0.f) {
            s->stereo=approach(s->stereo,p[6] && p[1] ? 1.f : 0.f,1.f/256);
            float second=color(&s->right,read_tap(s,&s->right));
            right=blend(left,second,s->stereo);
            if(!s->stereo) s->width=0.f;
        }
        s->feedback=approach(s->feedback,fb,1.f/512);
        s->flanger=approach(s->flanger,mode,1.f/256);
        s->loopLow+=.27f*(left-s->loopLow);
        float original=1.248f*(left-.54f*s->loopLow);
        float loop=blend(original,raw,s->flanger);
        // Short, flat feedback reinforces the entire low register. Reduce
        // injection before recirculation without EQ or changing the decay.
        float injection=1.f-s->flanger*s->feedback*s->feedback*
                        (.68f+.25f*unit(1.5f-s->manual));
        float write=injection*(send-s->wetDC)+s->feedback*loop;
        s->ring[s->write]=(int16_t)clip(write*8192.f,-32768.f,32767.f);
        if(++s->write==LINE) s->write=0;
        if(s->age<LINE) ++s->age;

        s->clean=approach(s->clean,clean,1.f/256);
        s->mix=approach(s->mix,mix,1.f/256);
        float level=llfx_volume_tick(&s->volume);
        if(s->clean==1.f && s->mix==0.f && level==1.f) continue;
        float gain=level*(1.f+1.6f*s->mix*(1.f-s->mix));
        float dg=gain*(1.f-s->mix),wg=gain*s->mix;
        float delta=(1.f-s->clean)*(dry-s->dryDC-input);
        pcm[0]=llfx_volts_to_pcm(dg*(llfx_pcm_to_volts(pcm[0])+delta)+wg*left);
        pcm[1]=llfx_volts_to_pcm(dg*(llfx_pcm_to_volts(pcm[1])+delta)+wg*right);
    }
}
