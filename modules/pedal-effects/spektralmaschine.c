// SPDX-License-Identifier: GPL-3.0-only
// Experimental additive spectral motion, CPU1 async wet, 48 kHz stereo I/O.
// 24 kHz capture/synthesis; FFT work is bounded per 128-frame worker job.
#include <stdint.h>
#define INL static inline __attribute__((always_inline))
enum { N=2048, MASK=N-1, V=32, CTRL=64, B=128, PCM=8388608 };
enum { IDLE, WAIT, CAPTURE, FFT, PEAKS, APPLY };
typedef struct { float freq, amp; } Peak;
typedef struct {
    float f, a, want_f, want_a, x, y, c, s;
    float phase, panphase, rate, panrate, gl, gr, dl, dr;
    float f_step; unsigned glide_left;
    float atom_gain, detune_phase;
} Voice;
typedef struct {
    float re[N], im[N], sine[N/4+1], hist[8];
    Peak peaks[V]; Voice voice[V];
    float fast, slow, activity, env, left, right, in0;
    unsigned init, table_at, phase, hist_at, tick, seed, mode, stage;
    unsigned pos, rev, wait, size, butterfly, scan, count, since, have, jobs;
    unsigned transforms, max_butterflies;
    unsigned input_active, pending, sustain, held, cancel, cancel_block;
    float edge_fast, edge_slow;
    unsigned onset_armed, onset_cooldown, onset_age;
    uint32_t atom_mask, atom_available, atom_seed;
    unsigned atom_limit;
    float atom_phase;
} State;
_Static_assert(sizeof(State)==21456,"manifest state size");
INL float absf(float x){return x<0?-x:x;}
INL float clamp(float x,float a,float b){return x<a?a:x>b?b:x;}
INL float wrap(float p){return p>=1.f?p-1.f:p<0.f?p+1.f:p;}
INL float sqrtf0(float x){if(x<=0.f)return 0.f;union{float f;uint32_t i;}u={x};u.i=(u.i>>1)+0x1fc00000u;float r=u.f;r=.5f*(r+x/r);return .5f*(r+x/r);}
INL float tab(const State*s,unsigned i){i&=MASK;unsigned q=i/(N/4),j=i&(N/4-1);float z=s->sine[(q&1)?N/4-j:j];return q>=2?-z:z;}
INL float sn(const State*s,float p){float f=wrap(p)*N;unsigned i=(unsigned)f;float a=tab(s,i);return a+(f-i)*(tab(s,i+1)-a);}
INL unsigned rand32(unsigned *x){unsigned a=*x;a^=a<<13;a^=a>>17;a^=a<<5;return *x=a;}
INL float unit(unsigned*x){return (rand32(x)&65535u)*(1.f/65536.f);}
INL unsigned u16(const uint8_t*p,unsigned i){return p[i]|((unsigned)p[i+1]<<8);}
INL int32_t pcm(float x){return (int32_t)clamp(x*PCM,-8.f*PCM,8.f*PCM-8.f);}
static void reset(State*s){
    // No full FFT array clearing: capture overwrites every location before FFT.
    s->init=1;s->table_at=0;s->phase=s->hist_at=s->tick=0;s->seed=271;s->mode=3;s->stage=IDLE;
    s->pos=s->rev=s->wait=s->size=s->butterfly=s->scan=s->count=s->have=s->jobs=0;
    s->transforms=s->max_butterflies=0;
    s->atom_mask=s->atom_available=s->atom_limit=0;s->atom_seed=0x5e9f23a1u;s->atom_phase=0.f;
    s->edge_fast=s->edge_slow=0.f;s->onset_armed=1;s->onset_cooldown=0;s->onset_age=24000;
    s->input_active=s->pending=s->sustain=s->held=s->cancel=s->cancel_block=0;s->since=24000;s->fast=s->slow=s->activity=s->env=s->left=s->right=s->in0=0.f;
    for(unsigned i=0;i<8;++i)s->hist[i]=0;
    for(unsigned i=0;i<V;++i){Voice*v=&s->voice[i];v->f=v->a=v->want_f=v->want_a=0;v->x=1;v->y=0;v->c=1;v->s=0;v->phase=unit(&s->seed);v->panphase=unit(&s->seed);v->rate=unit(&s->seed);v->panrate=unit(&s->seed);v->gl=v->gr=v->dl=v->dr=v->f_step=0;v->glide_left=0;v->atom_gain=0.f;v->detune_phase=wrap(v->phase+v->panphase);}
}
static void table_chunk(State*s){
    // Generate precise quarter-wave with a bounded polynomial in radians.
    unsigned end=s->table_at+64;if(end>N/4+1)end=N/4+1;
    for(unsigned i=s->table_at;i<end;++i){float x=i*(6.28318530718f/N),z=x*x;s->sine[i]=x*(1.f+z*(-1.f/6.f+z*(1.f/120.f+z*(-1.f/5040.f+z/362880.f))));}
    s->table_at=end;
}
static void start_capture(State*s){
    // Do not repeat the full settling delay for an onset queued during FFT.
    s->stage=WAIT;s->wait=s->onset_age<480u?480u-s->onset_age:1u;s->since=0;
}
INL void capture_sample(State*s,float x){
    unsigned i=s->pos,j=s->rev;s->re[j]=x*(.5f-.5f*tab(s,i+N/4));s->im[j]=0;
    unsigned b=N/2;while(b&&(j&b)){j^=b;b>>=1;}j^=b;s->rev=j;
    if(++s->pos==N){s->stage=FFT;s->size=2;s->butterfly=0;}
}
static void fft_chunk(State*s){
    unsigned done=0;
    while(done<256&&s->size<=N){unsigned half=s->size/2,t=s->butterfly,j=t&(half-1),i=(t-j)*2+j,k=i+half;
        unsigned step=N/s->size,ang=j*step;float c=tab(s,ang+N/4),q=-tab(s,ang),r=s->re[k]*c-s->im[k]*q,m=s->re[k]*q+s->im[k]*c;
        s->re[k]=s->re[i]-r;s->im[k]=s->im[i]-m;s->re[i]+=r;s->im[i]+=m;
        ++done;if(++s->butterfly==N/2){s->butterfly=0;s->size*=2;}
    }
    if(done>s->max_butterflies)s->max_butterflies=done;
    if(s->size>N){s->stage=PEAKS;s->scan=6;s->count=0;}
}
INL float power_at(const State*s,unsigned k){return s->re[k]*s->re[k]+s->im[k]*s->im[k];}
static void peaks_chunk(State*s){
    unsigned end=s->scan+96;if(end>555)end=555; // 65–6500 Hz at 24 kHz
    for(unsigned k=s->scan;k<end;++k){float b=power_at(s,k),a=power_at(s,k-1),c=power_at(s,k+1);if(b<=a||b<=c||b<.0001f)continue;
        unsigned j=s->count;if(j==V){j=0;for(unsigned i=1;i<V;++i)if(s->peaks[i].amp<s->peaks[j].amp)j=i;if(b<=s->peaks[j].amp)continue;}else ++s->count;
        // Parabolic interpolation of magnitude, not bin rounding.
        a=sqrtf0(a);c=sqrtf0(c);float m=sqrtf0(b),den=a-2.f*m+c;
        float d=den<-.000001f?clamp(.5f*(a-c)/den,-.5f,.5f):0.f;
        s->peaks[j].freq=(k+d)*(24000.f/N);s->peaks[j].amp=b;
    }
    s->scan=end;if(end==555)s->stage=APPLY;
}
// Assign a new partial without resetting the phase of an audible oscillator.
INL void target_peak(Voice*v, const Peak*p,unsigned glide_ticks){
    float dest=p->freq;
    if(glide_ticks && v->a>.000015f && v->f>0.f) {
        // FOLLOW refreshes amplitude without restarting an unchanged glide.
        if(absf(dest-v->want_f)>1.f || (!v->glide_left && absf(dest-v->f)>1.f)){
            v->f_step=(dest-v->f)/glide_ticks;v->glide_left=glide_ticks;
        } else if(v->glide_left) dest=v->want_f;
    } else {v->glide_left=0;v->f_step=0;}
    v->want_f=dest;v->want_a=sqrtf0(p->amp)*(4.f/N);
}
static void apply(State*s,unsigned glide_ticks){
    uint32_t used=0;float peak=0;for(unsigned i=0;i<s->count;++i)if(s->peaks[i].amp>peak)peak=s->peaks[i].amp;
    if(peak<.01f){s->stage=IDLE;return;}
    for(unsigned i=0;i<V;++i)s->voice[i].want_a=0;
    // First preserve nearby partials. Next, if GLIDE is enabled, pair the
    // remaining audible voices with the nearest unused relative frequency.
    for(unsigned pass=0;pass<(glide_ticks?2u:1u);++pass)
        for(unsigned i=0;i<V;++i){
            Voice*v=&s->voice[i];if(v->a<.000015f||v->want_a>0.f||v->f<=0.f)continue;
            float best=pass?1e20f:3.f+.012f*v->f;int j=-1;
            for(unsigned k=0;k<s->count;++k)if(!(used&(1u<<k))&&s->peaks[k].amp>=peak*.000081f){
                float f=s->peaks[k].freq,d=absf(f-v->f);
                if(pass)d/=f>v->f?f:v->f;
                if(d<best){best=d;j=(int)k;}
            }
            if(j>=0){used|=1u<<j;target_peak(v,&s->peaks[j],glide_ticks);}
        }
    // Unmatched new components use a free/fading voice; unmatched old ones
    // decay. Never invent a pitch trajectory from zero or allocate a second bank.
    for(unsigned k=0;k<s->count;++k)if(!(used&(1u<<k))&&s->peaks[k].amp>=peak*.000081f){
        unsigned j=0;float best=1e20f;for(unsigned i=0;i<V;++i){Voice*v=&s->voice[i];if(v->want_a==0.f&&v->a<best){best=v->a;j=i;}}
        target_peak(&s->voice[j],&s->peaks[k],0);
    }
    for(unsigned i=0;i<V;++i)if(s->voice[i].want_a==0.f)s->voice[i].glide_left=0;
    s->have=1;s->sustain=s->held||s->input_active;s->stage=IDLE;++s->transforms;
}
static void forget_voices(State*s){
    for(unsigned i=0;i<V;++i){Voice*v=&s->voice[i];v->a=v->want_a=v->f=v->want_f=v->gl=v->gr=v->dl=v->dr=v->f_step=0;v->glide_left=0;v->x=1;v->y=0;}
    s->have=0;s->left=s->right=0;
    s->atom_mask=s->atom_available=s->atom_limit=0;s->atom_phase=0.f;
    for(unsigned i=0;i<V;++i)s->voice[i].atom_gain=0.f;
}
// Select at most PARTICLES real partials without changing their frequencies,
// phase, amplitude tracking or pan. A random odd stride visits each voice
// once. Separate RNG means the full bank keeps the original motion phases.
static void atom_tick(State*s,unsigned limit,float hz){
    if(limit>=V){s->atom_limit=V;s->atom_phase=0.f;s->atom_available=0;s->atom_mask=0xffffffffu;return;}
    uint32_t available=0;unsigned n=0;
    for(unsigned i=0;i<V;++i)if(s->voice[i].want_a>.000001f){available|=1u<<i;++n;}
    unsigned changed=limit!=s->atom_limit||available!=s->atom_available;
    s->atom_limit=limit;s->atom_available=available;
    if(n<=limit){s->atom_mask=available;s->atom_phase=0.f;return;}
    s->atom_phase+=hz*(1.f/375.f);
    if(!changed&&s->atom_phase<1.f)return;
    s->atom_phase=changed?0.f:s->atom_phase-1.f;
    unsigned r=rand32(&s->atom_seed),j=r&31u,step=((r>>5)&31u)|1u;
    uint32_t next=0;unsigned left=limit;
    for(unsigned i=0;i<V&&left;++i){
        uint32_t bit=1u<<j;
        if(available&bit){next|=bit;--left;}
        j=(j+step)&31u;
    }
    // A refresh must change at least one selected partial when possible.
    if(next==s->atom_mask){
        uint32_t extra=available&~next;
        next=(next&(next-1u))|(extra&(0u-extra));
    }
    s->atom_mask=next;
}
// Normalize selected spectral energy, NOT the modulated audio envelope.
 // Cap the boost before the division, so weak partials cannot cause runaway.
 // Each voice interpolates its own normalized gain, avoiding an old boost
 // being applied to a newly selected louder partial during a crossfade.
static float atom_compensation(const State*s,unsigned atoms){
    if(atoms>=V)return 1.f;
    float all=0.f,selected=0.f;
    for(unsigned i=0;i<V;++i){
        float a=s->voice[i].want_a,e=a*a;
        all+=e;if(s->atom_mask&(1u<<i))selected+=e;
    }
    if(all<=0.f||selected<=0.f||selected>=all)return 1.f;
    // 10^(18/20) = 7.943282; compare squared gain to avoid tiny division.
    if(selected*63.095734f<=all)return 7.943282f;
    return clamp(sqrtf0(all/selected),1.f,7.943282f);
}
static void motion_tick(State*s,const uint8_t*p){
    float depth=p[5]*.01f,rate=p[6]*.01f,variation=p[7]*.01f,width=p[8]*.008f;
    // Retain v3 response through 100; extend only the upper range.
    float high=rate<=1.f?.13f+5.37f*rate*rate:5.5f+18.f*(rate-1.f);
    float lo=high*(1.f-.79f*clamp(variation,0.f,1.f));
    float extreme=clamp(variation-1.f,0.f,1.f);
    unsigned atoms=p[13];if(!atoms||atoms>V)atoms=V;
    atom_tick(s,atoms,high);
    float compensation=atom_compensation(s,atoms);
    // ±100 cents at 200%, ±25 at 150%. Slow independent drift; the base
    // spectral frequency remains untouched, including GLIDE matching.
    float detune=.057762265f*extreme*extreme;
    float atom_slew=.22f+.58f*clamp(depth*.5f,0.f,1.f);
    for(unsigned i=0;i<V;++i){Voice*v=&s->voice[i];float target=v->want_a;
        if(v->glide_left && u16(p,11)) {
            v->f+=v->f_step;if(!--v->glide_left)v->f=v->want_f;
        } else {
            v->glide_left=0;
            if(absf(v->want_f-v->f)>3.f+.012f*v->f){if(v->a>.000015f)target=0;else{v->f=v->want_f;v->x=1;v->y=0;}}
            else v->f+=(v->want_f-v->f)*.06f;
        }
        v->a+=(target-v->a)*(target>v->a?.025f:.10f);
        if(v->a<.000001f&&target==0)v->a=0;
        float f=v->f*(1.f/24000.f);
        if(detune>0.f){
            v->detune_phase=wrap(v->detune_phase+(.035f+.165f*v->panrate)*(1.f/375.f));
            float d=detune*sn(s,v->detune_phase);
            // exp(d) through degree three; <0.002 cent error at ±100 cents.
            f*=1.f+d+d*d*(.5f+d*(1.f/6.f));
        }
        v->c=sn(s,f+.25f);v->s=sn(s,f);
        // Correct the recurrent oscillator's radius at control rate.
        float norm=1.5f-.5f*(v->x*v->x+v->y*v->y);v->x*=norm;v->y*=norm;
        float speed=lo+(high-lo)*v->rate;
        // At 200%, rates range from almost static to RATE, with a heavy
        // bias towards slow partials. No additional random process or LFO.
        float q=v->rate*v->rate;q*=q;
        float wide=.005f+(high-.005f)*q;
        speed+=(wide-speed)*extreme;
        v->phase=wrap(v->phase+speed*(1.f/375.f));
        v->panphase=wrap(v->panphase+(.08f+.38f*high*v->panrate)*(1.f/375.f));
        float z=.5f+.5f*sn(s,v->phase),z2=z*z;
        float g=1.f+clamp(depth,0.f,1.f)*(.09f+1.25f*z2-1.f);
        // The upper half morphs into narrow, deep spectral pulses without
        // negative gains or a pitch modulation. Keep peak gain bounded.
        float hard=clamp((z2*z2-.12f)*2.4f,0.f,1.55f);
        g+=(hard-g)*clamp(depth-1.f,0.f,1.f);
        // Extreme motion can otherwise create seconds of exact silence and
        // make the host prematurely reclaim a still-decaying wet worker.
        // Only during release keep a -54 dB minimum per partial.
        if(!s->sustain && g<.002f)g=.002f;
        float pan=clamp(width*sn(s,v->panphase),-1.f,1.f);float a=v->a*g;
        if(atoms<V){
            float target_atom=(s->atom_mask&(1u<<i))?compensation:0.f;
            v->atom_gain+=(target_atom-v->atom_gain)*atom_slew;
            if(v->atom_gain<.00001f)v->atom_gain=0.f;
            a*=v->atom_gain;
        }else v->atom_gain=1.f;
        v->dl=(a*sqrtf0(1.f-pan)-v->gl)*(1.f/CTRL);v->dr=(a*sqrtf0(1.f+pan)-v->gr)*(1.f/CTRL);
    }
}
void llfx_process(void*state,const uint8_t*p,int32_t*io,unsigned frames){
    State*s=state;if(!s->init||p[16])reset(s);++s->jobs;
    unsigned mode=p[0]==2?2:1,attack=u16(p,1),release=u16(p,3);
    unsigned glide_ticks=(u16(p,11)*3u+4u)/8u;
    // LLFX_FOOT_UP (bit 0) is the right physical contact.
    unsigned raw_hold=p[15] && (p[18]&1u);
    if(p[21]!=s->cancel){s->cancel=p[21];s->cancel_block=raw_hold;}
    if(!raw_hold)s->cancel_block=0;
    unsigned hold=raw_hold&&!s->cancel_block;
    if(hold!=s->held){
        s->held=hold;s->pending=0;s->stage=IDLE;
        // Abort even an unfinished capture. Nothing from the input while
        // frozen may enter either the analysis window or the onset detector.
        s->sustain=hold&&s->have;
        s->fast=s->slow=s->activity=s->edge_fast=s->edge_slow=s->in0=0.f;
        s->input_active=0;s->onset_armed=1;s->onset_cooldown=0;
        s->onset_age=s->since=24000;s->hist_at=0;
        for(unsigned j=0;j<8;++j)s->hist[j]=0;
    }
    float rise=attack?1.f/(24.f*attack):1.f,fall=release?1.f/(24.f*release):1.f;
    if(s->table_at<N/4+1)table_chunk(s);
    unsigned ready=s->table_at==N/4+1;
    s->mode=mode;
    for(unsigned i=0;i<frames;++i){float l=s->left,r=s->right;
        if(!s->held){
            float input=((float)io[2*i]+(float)io[2*i+1])*(.5f/PCM);
            s->hist_at=(s->hist_at+1)&7;s->hist[s->hist_at]=input;
        }
        if(s->phase){
            if(!s->held){
            unsigned h=s->hist_at;
            float x=.5f*s->hist[(h-3)&7]+.28125f*(s->hist[(h-2)&7]+s->hist[(h-4)&7])-.03125f*(s->hist[h]+s->hist[(h-6)&7]);
            float a=absf(x),edge=absf(x-s->in0);s->in0=x;
            s->fast+=(a-s->fast)*(a>s->fast?.035f:.003f);
            s->slow+=(s->fast-s->slow)*.0006f;
            s->edge_fast+=(edge-s->edge_fast)*(edge>s->edge_fast?.05f:.006f);
            s->edge_slow+=(s->edge_fast-s->edge_slow)*.0008f;
            if(s->since<24000)++s->since;
            if(s->onset_age<24000)++s->onset_age;
            if(s->onset_cooldown)--s->onset_cooldown;
            // Adaptive onset: amplitude OR change in high-frequency energy.
            // Hysteresis and a 40 ms refractory period reject waveform ripple.
            unsigned active=s->fast>(s->input_active?.00020f:.00035f);
            if(!active || (s->fast<1.18f*s->slow+.00012f &&
                           s->edge_fast<1.25f*s->edge_slow+.00006f))s->onset_armed=1;
            unsigned onset=active && !s->onset_cooldown &&
                (!s->input_active || (s->onset_armed &&
                 (s->fast>1.45f*s->slow+.00012f ||
                  s->edge_fast>1.7f*s->edge_slow+.00010f)));
            if(onset){s->onset_armed=0;s->onset_cooldown=960;s->onset_age=0;
                s->pending=1;}
            if(!active&&s->input_active&&!s->held){s->sustain=0;s->pending=0;}
            s->input_active=active;
            if(ready && s->stage==IDLE && active &&
               (!s->have||s->pending||(mode==2&&s->since>12000))){
                start_capture(s);s->pending=0;
            }
            if(s->stage==WAIT&&s->wait&&!--s->wait){s->pos=s->rev=0;s->stage=CAPTURE;}
            if(s->stage==CAPTURE)capture_sample(s,x);
            }
            if(ready&&s->have){if(!s->tick)motion_tick(s,p);s->tick=(s->tick+1)&(CTRL-1);
                float ll=0,rr=0;for(unsigned j=0;j<V;++j){Voice*v=&s->voice[j];float xx=v->x*v->c-v->y*v->s,yy=v->x*v->s+v->y*v->c;v->x=xx;v->y=yy;v->gl+=v->dl;v->gr+=v->dr;ll+=yy*v->gl;rr+=yy*v->gr;}
                if(!s->held&&!s->input_active)s->sustain=0;
                s->env=clamp(s->env+(s->sustain?rise:-fall),0.f,1.f);
                float e=s->env*s->env, nl=ll*e,nr=rr*e;l=.5f*(s->left+nl);r=.5f*(s->right+nr);s->left=nl;s->right=nr;
                if(!s->sustain&&s->env==0.f)forget_voices(s);
            }
        }s->phase^=1;io[2*i]=pcm(l);io[2*i+1]=pcm(r);
    }
    if(!s->held){
        if(s->stage==FFT)fft_chunk(s);else if(s->stage==PEAKS)peaks_chunk(s);else if(s->stage==APPLY)apply(s,glide_ticks);
    }
}
#ifdef HOST_TEST
unsigned state_size(void){return sizeof(State);}
unsigned captures(void*state){return ((State*)state)->transforms;}
unsigned max_butterflies(void*state){return ((State*)state)->max_butterflies;}
float envelope(void*state){return ((State*)state)->env;}
float strongest_frequency(void*state){State*s=state;unsigned j=0;for(unsigned i=1;i<V;++i)if(s->voice[i].a>s->voice[j].a)j=i;return s->voice[j].f;}
uint32_t atom_selection(void*state){return ((State*)state)->atom_mask;}
uint32_t atom_available(void*state){return ((State*)state)->atom_available;}
float atom_voice_gain(void*state,unsigned i){return ((State*)state)->voice[i&31u].atom_gain;}
float atom_voice_target(void*state,unsigned i){return ((State*)state)->voice[i&31u].want_a;}
float atom_voice_freq(void*state,unsigned i){return ((State*)state)->voice[i&31u].f;}
float atom_voice_sin(void*state,unsigned i){return ((State*)state)->voice[i&31u].s;}
float atom_voice_cos(void*state,unsigned i){return ((State*)state)->voice[i&31u].c;}
unsigned voice_count(void*state){State*s=state;unsigned n=0;for(unsigned i=0;i<V;++i)n+=s->voice[i].a>.000015f;return n;}
#endif
