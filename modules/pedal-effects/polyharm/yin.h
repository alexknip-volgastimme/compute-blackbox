// SPDX-License-Identifier: GPL-3.0-or-later
// Pitschmaschine harm_period, split at lag boundaries. The mirrored history
// holds the analysis window and the oldest lag until the next hop arrives.
#ifdef YIN_BEND_RANGE
enum { YIN_WINDOW=32, YIN_HOP=600, FAST_MAX_LAG=120, BASS_MAX_LAG=76,
       YIN_SPAN=YIN_WINDOW+FAST_MAX_LAG, DEC_RING=YIN_SPAN+YIN_HOP/8 };
#elif defined(YIN_CLASSIC_RANGE)
enum { YIN_WINDOW=32, YIN_HOP=600, FAST_MAX_LAG=144, BASS_MAX_LAG=76,
       YIN_SPAN=YIN_WINDOW+FAST_MAX_LAG, DEC_RING=YIN_SPAN+YIN_HOP/12 };
#else
enum { YIN_WINDOW=32, YIN_HOP=384, FAST_MAX_LAG=94, BASS_MAX_LAG=76,
       YIN_SPAN=YIN_WINDOW+FAST_MAX_LAG, DEC_RING=YIN_SPAN+YIN_HOP/8 };
#endif
typedef struct {
    float history[DEC_RING+YIN_SPAN];
    unsigned head, filled, samples, hop, phase, end, lag, limit;
    float sum, lp, energy, lag_energy, cumulative, left, mid, left_diff, mid_diff;
    float candidate, error;
} Yin;

INLINE void yin_reset(Yin *y)
{
    y->head=y->filled=y->samples=y->hop=y->phase=y->lag=0;
    y->lp=y->sum=0.f;
}

INLINE float yin_energy(const float *x)
{
    float energy=0.f;
    for (unsigned i=0;i<YIN_WINDOW;++i) energy+=x[i]*x[i];
    return energy;
}

// Negative means an estimate is still pending. Zero is a completed unvoiced hop.
INLINE float yin_feed(Yin *y,float sample,int bass)
{
#ifdef YIN_BEND_RANGE
    // Keep at least three decimated samples per period on the upper guitar
    // frets. A short startup lag lets the first note establish an anchor.
    unsigned dec=8, minimum=3, maximum=FAST_MAX_LAG, startup=minimum+2;
#elif defined(YIN_CLASSIC_RANGE)
    unsigned dec=12, minimum=2, maximum=FAST_MAX_LAG, startup=minimum+2;
#else
    unsigned dec=bass ? 24 : 8, minimum=bass ? 3 : 4, maximum=bass ? BASS_MAX_LAG : FAST_MAX_LAG;
    unsigned startup=bass ? minimum+2 : maximum;
#endif
    y->sum+=sample;
    if (++y->samples==dec) {
        y->samples=0;
        y->lp+=.65f*(y->sum*(1.f/dec)-y->lp);
        y->sum=0.f;
        y->history[y->head]=y->lp;
        if (y->head<YIN_SPAN) y->history[y->head+DEC_RING]=y->lp;
        if (++y->head==DEC_RING) y->head=0;
        if (y->filled<DEC_RING) ++y->filled;
        if (++y->hop >= YIN_HOP/dec && y->filled>=YIN_WINDOW+startup) {
            y->hop=0;
            y->end=y->head<YIN_SPAN ? DEC_RING+y->head : y->head;
            unsigned available=y->filled-YIN_WINDOW;
            y->limit=available<maximum ? available : maximum;
            y->energy=yin_energy(y->history+y->end-YIN_WINDOW);
            if (y->energy<YIN_WINDOW*1.e-6f) { y->lag=0; return 0.f; }
            y->lag_energy=y->energy;
            y->cumulative=1.e-12f;
            y->left=y->mid=1.f;
            y->left_diff=y->mid_diff=y->candidate=y->error=0.f;
            y->lag=1;
            y->phase=0;
        }
    }
    if (!y->lag || (++y->phase & 3u)) return -1.f;
    unsigned lag=y->lag;
    const float *x=y->history+y->end-YIN_WINDOW, *past=x-lag;
    float diff=0.f;
    for (unsigned i=0;i<YIN_WINDOW;i+=4) {
        float a=x[i]-past[i], b=x[i+1]-past[i+1], c=x[i+2]-past[i+2], d=x[i+3]-past[i+3];
        diff+=a*a+b*b+c*c+d*d;
    }
    if (bass) {
        y->lag_energy+=past[0]*past[0]-past[YIN_WINDOW]*past[YIN_WINDOW];
        float dot=.5f*(y->energy+y->lag_energy-diff);
        diff=dot>0.f && y->lag_energy>1.e-9f ? y->energy-dot*dot/y->lag_energy : y->energy;
        if (diff<0.f) diff=0.f;
    }
    y->cumulative+=diff;
    float right=diff*lag/y->cumulative;
    int dip=lag>minimum && y->mid<=y->left && y->mid<right;
    int accepted=y->mid<.20f;
    if (dip && !accepted && !bass && lag<=7 && y->mid<.32f) {
        // The high guitar E lies halfway between decimated lags at 48 kHz.
        // Evaluate the interpolated CMND minimum before accepting its octave below.
        float slope=y->left-right, curve=y->left+right-2.f*y->mid;
        accepted=slope*slope > 8.f*curve*(y->mid-.17f);
    }
    // Upper bass notes also land between short lags. A marginal integer
    // minimum must explain at least 97.5% of the window at its fractional lag.
    int short_bass=bass && lag<=18;
    if (dip && (accepted || (short_bass && y->mid<.4f))) {
        float curve=y->left_diff+diff-2.f*y->mid_diff;
        float frac=curve>0.f ? .5f*(y->left_diff-diff)/curve : 0.f;
        frac=frac<-.5f ? -.5f : frac>.5f ? .5f : frac;
        float period=(lag-1)+frac, error=y->mid_diff;
        // At 48 kHz a bass period can fall between integer lags while two
        // periods nearly coincide with one. Score that fractional lag before
        // letting a later minimum replace the fundamental.
#ifdef YIN_BEND_RANGE
        int fractional_check=bass || lag<=8;
#else
        int fractional_check=bass;
#endif
        if (fractional_check && error>y->energy*.004f && __builtin_fabsf(frac)>.025f) {
            const float *center=past+1, *adjacent=frac>0.f ? past : past+2;
            float norm=1.e-12f, dot=0.f, blend=__builtin_fabsf(frac);
            for (unsigned i=0;i<YIN_WINDOW;++i) {
                float sample=center[i]+blend*(adjacent[i]-center[i]);
                norm+=sample*sample;
                dot+=sample*x[i];
            }
            error=dot>0.f ? y->energy-dot*dot/norm : y->energy;
        }
        float floor=y->energy*(short_bass ? .025f : .004f);
        if ((accepted || error<floor) &&
            (!bass || !y->candidate || (error<.38f*y->error && y->error>y->energy*.004f))) {
            y->candidate=period;
            y->error=error;
        }
        if (!bass || (y->candidate && y->error<floor)) lag=y->limit;
    }
    if (lag==y->limit) {
        y->lag=0;
        if (bass && y->limit<maximum && 2.f*y->candidate+1.f>y->limit) return 0.f;
        return y->candidate*dec;
    }
    y->left=y->mid; y->mid=right;
    y->left_diff=y->mid_diff; y->mid_diff=diff;
    ++y->lag;
    return -1.f;
}
