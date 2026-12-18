// SPDX-License-Identifier: GPL-3.0-or-later
// PITSCH distributes a decimated lag scan across audio samples. Like
// MIDIMASCHINE, score waveform amplitudes to distinguish alternating cycles.
// A sparse comparison gives the low-B scan a long window at bounded cost.
enum { PITCH_DEC=12, PITCH_WINDOW=32, PITCH_LAG=150, PITCH_HOP=40,
       PITCH_SPAN=3*PITCH_WINDOW+PITCH_LAG, PITCH_RING=PITCH_SPAN+PITCH_HOP };

typedef struct {
    float history[PITCH_RING+PITCH_SPAN];
    unsigned head, filled, dec, hop, phase, end, lag, limit;
    float dc, low, sum, left, mid, period, score;
} BassPitch;

INLINE void bass_pitch_reset(BassPitch *d)
{
    d->head=d->filled=d->dec=d->hop=d->phase=d->lag=0;
    d->dc=d->low=d->sum=0.f;
}

INLINE unsigned pitch_stride(unsigned lag)
{
    return lag<32 ? 1 : lag<64 ? 2 : 3;
}

INLINE float pitch_match(const float *end,unsigned step,unsigned lag,float fraction)
{
    const float *x=end-PITCH_WINDOW*step, *past=x-lag;
    int neighbor=fraction<0.f ? 1 : -1;
    float blend=__builtin_fabsf(fraction), diff=0.f, energy=0.f;
    for(unsigned i=0;i<PITCH_WINDOW;++i,x+=step,past+=step) {
        float a=*x, b=*past;
        if(blend) b+=blend*(past[neighbor]-b);
        float error=a-b;
        diff+=error*error;
        energy+=a*a+b*b;
    }
    return energy>1.6e-6f ? diff/energy : 1.f;
}

// Negative while a scan is in progress, zero for an unvoiced window.
INLINE float bass_pitch(BassPitch *d,float input)
{
    d->dc+=(input-d->dc)*.002f;
    d->low+=(input-d->dc-d->low)*.14f;
    d->sum+=d->low;
    if(++d->dec==PITCH_DEC) {
        float sample=d->sum*(1.f/PITCH_DEC);
        d->dec=0;
        d->sum=0.f;
        d->history[d->head]=sample;
        if(d->head<PITCH_SPAN) d->history[d->head+PITCH_RING]=sample;
        if(++d->head==PITCH_RING) d->head=0;
        if(d->filled<PITCH_RING) ++d->filled;
        if(++d->hop>=PITCH_HOP && d->filled>=PITCH_WINDOW+8) {
            d->hop=0;
            d->end=d->head<PITCH_SPAN ? d->head+PITCH_RING : d->head;
            unsigned limit=d->filled-PITCH_WINDOW;
            if(limit>=32 && d->filled<32+2*PITCH_WINDOW) limit=31;
            else if(limit>=32) limit=d->filled-2*PITCH_WINDOW;
            if(limit>=64 && d->filled<64+3*PITCH_WINDOW) limit=63;
            else if(limit>=64) limit=d->filled-3*PITCH_WINDOW;
            d->limit=limit<PITCH_LAG ? limit : PITCH_LAG;
            d->left=d->mid=d->score=1.f;
            d->phase=0;
            d->period=0.f;
            d->lag=1;
        }
    }
    if(!d->lag || ++d->phase<3) return -1.f;
    d->phase=0;
    const float *end=d->history+d->end;
    unsigned lag=d->lag;
    unsigned step=pitch_stride(lag);
    float right=pitch_match(end,step,lag,0.f);
    if(lag>=4 && d->mid<=d->left && d->mid<right && d->mid<.45f) {
        float l=d->left-d->mid, r=right-d->mid;
        float fraction=.5f*(l-r)/(l+r);
        // Evaluate the interpolated waveform before preferring a multiple.
        float error=pitch_match(end,pitch_stride(lag-1),lag-1,fraction);
        if(error<.22f && (!d->period || (d->score>.022f && error<.55f*d->score))) {
            d->period=(lag-1)+fraction;
            d->score=error;
        }
    }
    if(lag==d->limit || (d->period && d->score<=.022f && lag>2.f*d->period+1.f)) {
        d->lag=0;
        float octave=2.f*d->period+1.f;
        if(octave<=PITCH_LAG && octave>d->limit) return 0.f;
        return d->period*PITCH_DEC;
    }
    d->left=d->mid;
    d->mid=right;
    ++d->lag;
    return -1.f;
}
