// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/pedal-effects/quadramaschine/quadramaschine.c"

static Quad state;
static uint8_t port[LLFX_RAW_INPUT_PORT_BYTES];
static int32_t raw[32];

static void set(unsigned bit,unsigned width,unsigned value)
{
    uint8_t *p=port;
    for (unsigned i=0;i<width;++i,++bit) {
        unsigned mask=1u<<(bit%8);
        p[bit/8]=(p[bit/8]&~mask) | ((value>>i)&1u ? mask : 0);
    }
}

static void reset(void)
{
    memset(&state,0,sizeof state);
    memset(port,0,sizeof port);
    port[LLFX_BPM]=120;
    set(WET,7,MIX_UNITY);
    const int32_t *input=raw;
    memcpy(port+LLFX_RAW_INPUT_OFFSET,&input,sizeof input);
    for (unsigned v=0;v<VOICES;++v) {
        unsigned b=FIRST_VOICE+v*VOICE_BITS;
        set(b+VOL,6,VOICE_UNITY);
        set(b+PAN,5,10);
    }
}

static void check_shift(int poly)
{
    reset();
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+INTERVAL,6,32);
    const float tones[2]={173.f,463.f};
    float shifted[2]={0}, unshifted[2]={0}, shifted_q[2]={0}, unshifted_q[2]={0};
    for (unsigned n=0;n<48000;n+=16) {
        int32_t pcm[32];
        for (unsigned i=0;i<16;++i) {
            float t=(n+i)*(6.283185307f/48000.f);
            float x=sinf(tones[0]*t);
            if (poly) x+=sinf(tones[1]*t);
            pcm[2*i]=pcm[2*i+1]=(int32_t)(500000.f*x);
        }
        llfx_process(&state,port,pcm,16);
        if (n<12000) continue;
        for (unsigned i=0;i<16;++i) {
            float t=(n+i)*(6.283185307f/48000.f);
            for (unsigned k=0;k<(poly ? 2u : 1u);++k) {
                shifted[k]+=pcm[2*i]*sinf(1.498307077f*tones[k]*t);
                shifted_q[k]+=pcm[2*i]*cosf(1.498307077f*tones[k]*t);
                unshifted_q[k]+=pcm[2*i]*cosf(tones[k]*t);
                unshifted[k]+=pcm[2*i]*sinf(tones[k]*t);
            }
        }
    }
    for (unsigned k=0;k<(poly ? 2u : 1u);++k)
        assert(hypotf(shifted[k],shifted_q[k])>4.f*hypotf(unshifted[k],unshifted_q[k]));
}

static void check_alias_and_glide(void)
{
    reset();
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PAN,5,0);
    set(FIRST_VOICE+INTERVAL,6,49);
    double energy=0;
    for (unsigned n=0;n<24000;++n) {
        int32_t sample=(int32_t)(2097152.f*sinf(n*(6.283185307f*10000/48000)));
        int32_t pcm[2]={sample,sample};
        llfx_process(&state,port,pcm,1);
        if (n>=12000) energy+=(double)pcm[0]*pcm[0];
    }
    // A +24 ST shift must suppress the 8 kHz fold of a 10 kHz carrier.
    assert(sqrt(energy/12000)<8388608*.001);
    set(FIRST_VOICE+INTERVAL,6,25);
    for (unsigned n=1;n<=1152;++n) {
        int32_t pcm[2]={0};
        llfx_process(&state,port,pcm,1);
        if (n==576) assert(fabsf(state.voice[0].ratio-2.5f)<.0001f);
    }
    assert(state.voice[0].ratio==1.f && !state.voice[0].glide_left);
}

static void check_volume_steps(void)
{
    const int32_t input=524288;
    for (unsigned voice=0;voice<VOICES;++voice) {
        for (int db=-56;db<=6;++db) {
            reset();
            unsigned base=FIRST_VOICE+voice*VOICE_BITS;
            set(base,6,25);
            set(base+VOL,6,(unsigned)(VOICE_UNITY+db));
            set(base+PAN,5,0);
            int32_t pcm[2]={input,input};
            llfx_process(&state,port,pcm,1);
            int32_t expected=(int32_t)(input*pow(10.0,db/20.0));
            assert(abs(pcm[0]-expected)<=4 && !pcm[1]);
        }
    }
}

static void render(unsigned frames,float freq)
{
    for (unsigned i=0;i<frames;i+=8) {
        int32_t pcm[16];
        for (unsigned k=0;k<8;k++)
            pcm[2*k]=pcm[2*k+1]=raw[2*k]=raw[2*k+1]=(int32_t)(1400000.f*sinf((i+k)*freq*6.2831853f/48000));
        llfx_process(&state,port,pcm,8);
    }
}

// Feed the actual detector a continuous fretless line, then re-attack.
static void fretless(void)
{
    reset();
    set(MODE,1,1);
    set(GLIDE,7,100);
    set(FIRST_VOICE,6,28);
    double phase=0;
    for (int n=0;n<96000;n+=8) {
        int32_t pcm[16];
        for (int i=0;i<8;i++) {
            int t=n+i;
            double note=t<24000 ? 36+.4*sin(t*6.283185307*5/48000) :
                        t<48000 ? 36+(t-24000)/12000. : t<80000 ? 38 : 40;
            phase+=6.283185307*440*exp2((note-69)/12)/48000;
            int sample=t>=68000 && t<80000 ? 0 : (int)(sin(phase)*1200000);
            pcm[2*i]=pcm[2*i+1]=raw[2*i]=raw[2*i+1]=sample;
        }
        llfx_process(&state,port,pcm,8);
        if (n>12000 && n<39000) assert(state.note==36);
        if (n>58000 && n<68000) assert(state.note==38);
    }
    assert(state.note==40);
}

static void tracking(void)
{
    reset();
    state.glide=100;
    state.diatonic=1;
    track_pitch(&state,60.f,1);
    for (int i=0;i<80;i++) track_pitch(&state,60.f+.65f*sinf(i*.35f),0);
    assert(state.note==60 && degree_shift(&state,2)==4);
    for (int i=0;i<14;i++) track_pitch(&state,60.f+.1f*i,0);
    assert(state.note==60);
    for (int i=0;i<10;i++) track_pitch(&state,62.f,0);
    assert(state.note==62 && degree_shift(&state,2)==3);
    track_pitch(&state,64.f,1);
    assert(state.note==64);
    for (int i=0;i<10;i++) track_pitch(&state,65.f,0);
    assert(state.note==65);
    for (int k=0;k<3;k++) {
        reset();
        set(MODE,1,1);
        set(GLIDE,7,25);
        set(FIRST_VOICE,6,32);
        float f=k==0 ? 30.868f : k==1 ? 41.203f : 110.f;
        render(24000,f);
        printf("YIN %.3f Hz note %u\n",f,state.note);
        assert(state.note==(k==0 ? 23u : k==1 ? 28u : 45u));
    }
}

static void detune(void)
{
    reset();
    set(FIRST_VOICE,6,25);
    set(FIRST_VOICE+VOICE_BITS,6,25);
    set(FIRST_VOICE+PAN,5,0);
    set(FIRST_VOICE+VOICE_BITS+PAN,5,20);
    int32_t pair[2]={500000,500000};
    llfx_process(&state,port,pair,1);
    set(DETUNE,6,1);
    llfx_process(&state,port,pair,1);
    assert(pair[0]>490000 && pair[1]==pair[0] && state.voice[1].glide_left==1151);
    reset();
    set(DETUNE,6,50);
    for (unsigned n=1;n<=4;n++) {
        set(FIRST_VOICE+(n-1)*VOICE_BITS,6,25);
        render(1200,220);
        for (unsigned i=0;i<n;i++) {
            float cents=n==1 ? 0.f : 100.f*i/(n-1)-50.f;
            assert(fabsf(state.voice[i].cents-cents)<.0001f);
            assert(fabsf(state.voice[i].ratio-exp2f(cents/1200.f))<.0001f);
        }
    }
    assert(!state.yin.filled && !state.tracking);
    set(FIRST_VOICE+VOICE_BITS,6,0);
    set(MODE,1,1);
    render(8,110);
    assert(state.active==13 && !state.voice[1].age && state.voice[2].cents==0.f);
    set(MODE,1,0);
    set(DETUNE,6,0);
    render(2400,110);
    assert(state.active==13 && state.leader[3]==0 && !state.tracking);
}

static void drive(void)
{
    reset();
    set(DRY,6,61);
    set(FIRST_VOICE,6,25);
    set(FIRST_VOICE+PAN,5,0);
    set(SHAPE,7,100);
    set(FOLD,7,100);
    int32_t pcm[2]={123456,-23456};
    llfx_process(&state,port,pcm,1);
    assert(abs(pcm[0]-173456)<3 && pcm[1]==-23456 && !state.voice[0].previous);
    for (int i=0;i<25000;i++) {
        if (!i) set(DRIVE,7,100);
        if (i==16000) set(FOLD,7,0);
        if (i==21000) set(DRIVE,7,0);
        pcm[0]=524288;
        pcm[1]=-12345;
        llfx_process(&state,port,pcm,1);
        assert(pcm[1]==-12345 && abs(pcm[0])<LLFX_BUS_FS);
        if (i==15999) assert(abs(pcm[0]-524288)<50);
    }
    assert(!state.ramp_left && abs(pcm[0]-780259)<3);
    assert(!state.voice[0].dc && !state.voice[0].previous);
    set(DRIVE,7,100);
    for (int i=0;i<500;i++) {
        pcm[0]=pcm[1]=0;
        llfx_process(&state,port,pcm,1);
        assert(!pcm[0] && !pcm[1]);
    }
    assert(distort(-1,1,0)>-.01f && distort(1,1,0)==1);
    assert(distort(.25f,0,1)>distort(.75f,0,1));
    assert(distort(1.25f,0,1)>distort(.75f,0,1));
}

int main(void)
{
    check_shift(0);
    check_shift(1);
    check_alias_and_glide();
    check_volume_steps();
    detune();
    drive();
    tracking();
    fretless();
    printf("PASS four voices, levels, detune, tracking, clipping, DC and dry isolation (%zu B)\n",sizeof(Quad));
}
