// SPDX-License-Identifier: GPL-3.0-only
// MISTRESS, measured Mooer E-Lady. Shared mono history and left feedback.
#include "dsp.h"
#include "volume.h"

enum { SIZE=512, MASK=SIZE-1, TICK=16 };
typedef struct {
    float lag, step, high, low, shelf;
} Tap;
typedef struct { float high, low; } Direct;
typedef struct {
    float line[SIZE];
    unsigned write, age, tick, running;
    Tap left, right;
    Direct dry[2];
    LlfxVolume volume;
    float phase, hz, width, stereo, mix, gain, boost, feedback;
} Mistress;
_Static_assert(sizeof(Mistress)==2168, "update manifest");

INLINE float move(float x, float goal, float step)
{
    return goal>x+step ? x+step : goal<x-step ? x-step : goal;
}

// One-pole section with unity DC gain, pole p, numerator (1-p)*[1-b,b].
INLINE float low(float *state, float x, float p, float b)
{
    float a=(1.f-p)*x;
    float y=*state+(1.f-b)*a;
    *state=b*a+p*y;
    return y;
}

INLINE float direct(Direct *s, float x, float mix)
{
    float high=x-low(&s->high,x,.99818f,.5f);
    float dry=low(&s->low,high,.07679f,.6781f);
    // Fade the measured dry EQ out towards a transparent Mix 0.
    float amount=mix<.5f ? mix*2.f : 1.f;
    return x+amount*(1.17856f*dry-x);
}

// Four-point Lagrange interpolation. Reset invalidates history in constant time.
INLINE float read_line(Mistress *s, Tap *t)
{
    t->lag+=t->step;
    unsigned n=(unsigned)t->lag;
    if(s->age+1<n) return 0.f;
    float f=t->lag-n;
    unsigned at=s->write-n;
    float a=s->line[(at+1)&MASK], b=s->line[at&MASK];
    float c=s->line[(at-1)&MASK], d=s->line[(at-2)&MASK];
    if(s->age<n+2) {
        d=0.f;
        if(s->age<n+1) c=0.f;
        if(s->age<n) b=0.f;
    }
    float y=(1.f-f)*(2.f-f)*(.5f*(1.f+f)*b-f*a/6.f)
           +f*(1.f+f)*(.5f*(2.f-f)*c-(1.f-f)*d/6.f);
    return y-low(&t->high,y,.98162f,.5f);
}

INLINE float wet(Tap *t, float raw)
{
    float x=low(&t->low,raw,.46115f,.66372f);
    return x-.28975f*low(&t->shelf,x,.77973f,.5f);
}

// In Normal the low end moves only slightly. Range sets most of the high end.
// The clock-control low pass rounds the corners and reduces fast excursion.
INLINE void glide(Tap *t, float phase, float base, float span, unsigned cold)
{
    float wave=phase<.506f ? phase*(1.f/.506f) : (1.f-phase)*(1.f/.494f);
    float target=base+span*wave;
    if(cold) t->lag=target;
    t->step=(target-t->lag)*(.00718f/TICK);
}

INLINE void update(Mistress *s, const uint8_t *p, unsigned cold)
{
    float hz=llfx_sync_hz(p,.045f*exp2_control(.07994982f*p[0]));
    hz=hz>50.f ? 50.f : hz;
    s->hz=cold ? hz : s->hz+.025f*(hz-s->hz);
    s->phase=wrap1(s->phase+s->hz*(TICK/48000.f));
    float range=.01f*p[1], scale=.8f+.004f*p[6];
    // Filter measurements at the stops, quarters and centre (frames).
    float base=38.f+5.f*range;
    if(p[5]) {
        if(range<.25f) base=37.5f+266.6f*range;
        else if(range<.5f) base=104.15f+251.6f*(range-.25f);
        else if(range<.75f) base=167.05f+280.f*(range-.5f);
        else base=237.05f+233.f*(range-.75f);
    }
    float span=p[5] ? 0.f : 87.f+189.f*range;
    glide(&s->left,s->phase,base*scale,span*scale,cold);
    float width=p[5] ? 0.f : .005f*p[7];
    if(width>0.f && !s->stereo) {
        s->right.lag=s->left.lag;
        s->right.high=s->left.high;
        s->right.low=s->left.low;
        s->right.shelf=s->left.shelf;
        s->width=width;
    }
    if(width>0.f) s->width=move(s->width,width,.002f);
    if(s->width>0.f)
        glide(&s->right,wrap1(s->phase+s->width),base*scale,span*scale,cold);
    s->tick=TICK;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Mistress *s=state;
    float mix=.01f*p[3], c=.01f*p[2];
    // Color changes the first wet arrival as well as the loop.
    float gain=c<.25f ? 1.012f*c : c<.5f ? .253f+1.464f*(c-.25f)
          : c<.75f ? .619f+.904f*(c-.5f) : .845f+.36f*(c-.75f);
    float boost=c<.25f ? .768f+.676f*c : c<.5f ? .937f+.964f*(c-.25f)
           : c<.75f ? 1.178f+.632f*(c-.5f) : 1.336f+.28f*(c-.75f);
    unsigned cold=!s->running || p[LLFX_RESET];
    if(cold) {
        s->running=1;
        s->write=s->age=s->tick=0;
        s->left.high=s->left.low=s->left.shelf=0.f;
        s->dry[0].high=s->dry[0].low=s->dry[1].high=s->dry[1].low=0.f;
        s->phase=.253f;
        s->feedback=s->width=s->stereo=0.f;
        s->volume.phase=0;
        s->gain=gain;
        s->boost=boost;
        s->mix=mix;
    }
    llfx_volume_set(&s->volume,p[4]);
    for(unsigned i=0;i<frames;i++,pcm+=2) {
        if(!s->tick) { update(s,p,cold); cold=0; }
        --s->tick;
        s->mix=move(s->mix,mix,1.f/256);
        s->gain=move(s->gain,gain,1.f/512);
        s->boost=move(s->boost,boost,1.f/512);
        float raw=read_line(s,&s->left);
        float left=wet(&s->left,raw), right=left;
        if(s->width>0.f) {
            s->stereo=move(s->stereo,p[7] && !p[5] ? 1.f : 0.f,1.f/256);
            float second=wet(&s->right,read_line(s,&s->right));
            right+=s->stereo*(second-left);
            if(!s->stereo) s->width=0.f;
        }
        float loop=low(&s->feedback,raw,.28818f,.18208f);
        s->line[s->write]=llfx_mono(pcm)+s->gain*loop;
        s->write=(s->write+1)&MASK;
        if(s->age<SIZE) ++s->age;
        float vol=llfx_volume_tick(&s->volume);
        float a=vol*(1.f-s->mix), b=vol*2.f*s->mix*s->boost;
        pcm[0]=llfx_audio_sample(a*direct(&s->dry[0],pcm[0],s->mix)+b*left);
        pcm[1]=llfx_audio_sample(a*direct(&s->dry[1],pcm[1],s->mix)+b*right);
    }
}
