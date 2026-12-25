// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../modules/pedal-effects/doubletrack.c"

typedef struct {
    Doubletrack state;
    uint8_t port[LLFX_RAW_INPUT_PORT_BYTES];
    int32_t raw[2];
    int32_t pcm[2];
} Fixture;

static void start(Fixture *f,unsigned tight,unsigned drift,unsigned width,unsigned mix)
{
    memset(f,0,sizeof(*f));
    f->port[TIGHT]=tight;
    f->port[DRIFT]=drift;
    f->port[WIDTH]=width;
    f->port[MIX]=mix;
    const int32_t *raw=f->raw;
    memcpy(f->port+LLFX_RAW_INPUT_OFFSET,&raw,sizeof(raw));
}

static void sample(Fixture *f,int32_t graph,int32_t raw)
{
    f->raw[1]=raw;
    f->pcm[0]=f->pcm[1]=graph;
    llfx_process(&f->state,f->port,f->pcm,1);
}

static void routing(void)
{
    Fixture f;
    start(&f,65,30,100,0);
    sample(&f,-1000000,0);
    assert(f.pcm[0]==-1000000 && f.pcm[1]==0);
    start(&f,65,30,50,0);
    sample(&f,1000000,0);
    assert(abs(f.pcm[0]-923880)<20 && abs(f.pcm[1]-382683)<20);
    start(&f,65,30,100,100);
    unsigned first=0;
    for (unsigned i=0;i<2000;++i) {
        sample(&f,i==0 ? 1000000 : 0,i==0 ? 1000000 : 0);
        assert(f.pcm[0]==0);
        if (!first && f.pcm[1]!=0) first=i;
    }
    assert(first>=MIN_DELAY && first<=MAX_DELAY);
    start(&f,65,100,0,50);
    for (unsigned i=0;i<3000;++i) {
        sample(&f,i==500 ? 1000000 : 0,i==0 ? 1000000 : 0);
        assert(f.pcm[0]==f.pcm[1]);
        if (i<500) assert(f.pcm[0]==0);
    }
    // A reset invalidates the occupied ring even if the host reuses its memory.
    f.port[LLFX_RESET]=1;
    sample(&f,0,0);
    f.port[LLFX_RESET]=0;
    for (unsigned i=0;i<HISTORY;++i) {
        sample(&f,0,0);
        assert(f.pcm[0]==0 && f.pcm[1]==0);
    }
}

static void closely_spaced_picks(unsigned tight,unsigned middle)
{
    Fixture f;
    start(&f,tight,0,100,100);
    unsigned peaks=0,last=0;
    for (unsigned i=0;i<4000;++i) {
        int32_t hit=i==32 ? 250000 : i==middle ? 390000 : i==1600 ? 900000 : 0;
        sample(&f,hit,hit);
        if (abs(f.pcm[1])>160000 && i-last>100) {
            ++peaks;
            last=i;
        }
    }
    assert(peaks==3);
}

static void stable_tone(double frequency)
{
    Fixture f;
    start(&f,65,30,100,100);
    double dry=0,wet=0;
    for (unsigned i=0;i<4*48000;++i) {
        int32_t x=(int32_t)(400000*sin((6.283185307179586*frequency/48000)*i));
        sample(&f,x,0);
        dry+=(double)x*x;
        wet+=(double)f.pcm[1]*f.pcm[1];
        if ((i+1)%1920==0) {
            // Each 40 ms window stays within -4.5/+3 dB of the steady source.
            if (i>9600) assert(wet>.355*dry && wet<2*dry);
            dry=wet=0;
        }
    }

    f.port[DRIFT]=100;
    for (unsigned i=0;i<16000;++i) sample(&f,0,0);
    f.port[DRIFT]=0;
    for (unsigned i=0;i<10000;++i) sample(&f,0,0);
    assert(f.state.drift==0.f);
    uint32_t phases[BANDS];
    for (unsigned k=0;k<BANDS;++k) phases[k]=f.state.band[k].phase;
    for (unsigned i=0;i<4800;++i) sample(&f,0,0);
    for (unsigned k=0;k<BANDS;++k) assert(f.state.band[k].phase==phases[k]);
}

int main(void)
{
    routing();
    closely_spaced_picks(0,1096);
    closely_spaced_picks(65,1216);
    stable_tone(280);
    stable_tone(1900);
    puts("PASS DOUBLETRACK routing, RAW isolation, reset, tap splices and spectral stability");
}
