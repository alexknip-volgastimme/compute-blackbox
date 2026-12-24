// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../modules/pedal-effects/env-shaper.c"

enum { RATE=48000, PROBE_LEVEL=1000000, STEREO_RATIO=3 };
typedef struct {
    EnvShaper effect;
    uint8_t port[LLFX_RAW_INPUT_PORT_BYTES];
    int32_t raw[2];
    int32_t out[2];
} Fixture;

static void start(Fixture *f, int ad, int filter)
{
    memset(f,0,sizeof(*f));
    const uint8_t defaults[]={24,27,60,ad,filter,49,35};
    memcpy(f->port,defaults,sizeof(defaults));
    const int32_t *raw=f->raw;
    memcpy(f->port+LLFX_RAW_INPUT_OFFSET,&raw,sizeof(raw));
}

static int32_t process(Fixture *f, int32_t detector, int32_t audio)
{
    f->raw[0]=detector;
    f->raw[1]=(-detector)&0xffffff;
    f->out[0]=audio;
    f->out[1]=-audio*STEREO_RATIO;
    llfx_process(&f->effect,f->port,f->out,1);
    assert(abs(f->out[1]+STEREO_RATIO*f->out[0])<64);
    return f->out[0];
}

static void ad_times(void)
{
    Fixture f;
    start(&f,1,0);
    int32_t before=0;
    for (unsigned i=0;i<2*RATE;++i) {
        int32_t y=process(&f,150000,PROBE_LEVEL);
        assert(abs(y-before)<1000);
        if (i==TICK+RATE*80/1000-1) assert(abs(y-PROBE_LEVEL)<4);
        if (i>=TICK+RATE*380/1000) assert(y==0);
        before=y;
    }
    start(&f,1,0);
    f.port[ATTACK]=48;
    f.port[DECAY]=0;
    for (unsigned i=0;i<TICK+RATE*2+RATE/200+1;++i) {
        int32_t y=process(&f,150000,PROBE_LEVEL);
        if (i==TICK+RATE-1) assert(abs(y-PROBE_LEVEL/2)<20);
        if (i==TICK+2*RATE-1) assert(abs(y-PROBE_LEVEL)<4);
        if (i==TICK+2*RATE+RATE/200) assert(y==0);
    }
    start(&f,1,0);
    f.port[ATTACK]=0;
    f.port[DECAY]=48;
    for (unsigned i=0;i<5*RATE+2*TICK+1;++i) {
        int32_t y=process(&f,150000,PROBE_LEVEL);
        if (i==2*TICK-1) assert(y==PROBE_LEVEL);
        if (i==5*RATE+2*TICK) assert(y==0);
    }
}

static void low_b(void)
{
    Fixture f;
    start(&f,1,0);
    int32_t last=0;
    unsigned hits=0, previous_cooldown=0;
    for (unsigned i=0;i<2*RATE;++i) {
        // Decaying low B, repicked while the first note is still sounding.
        double t=(double)i/RATE;
        double age=i<RATE/5 ? t : t-.2;
        int32_t x=(int32_t)(180000*exp(-4*age)*sin(2*3.141592653589793*30.87*t));
        int32_t y=process(&f,x,PROBE_LEVEL);
        if (f.effect.cooldown>previous_cooldown) ++hits;
        previous_cooldown=f.effect.cooldown;
        assert(abs(y-last)<22000);  // 2 ms smooth restart at maximum depth.
        last=y;
        if (i==RATE/5-1) assert(hits==1 && y>100000);
        if (i>RATE*65/100) assert(y==0);
    }
    assert(hits==2);

    const unsigned picks[]={0,6240,12480,21600,32640};
    for (unsigned phase=0;phase<4;++phase) {
        start(&f,1,0);
        hits=previous_cooldown=0;
        unsigned pick=0;
        for (unsigned i=0;i<2*RATE;++i) {
            if (pick+1<sizeof(picks)/sizeof(*picks) && i==picks[pick+1]) ++pick;
            double time=(double)i/RATE, age=(double)(i-picks[pick])/RATE;
            int32_t x=(int32_t)(500000*exp(-8*age)*sin(2*3.141592653589793*30.87*time+.8*phase));
            process(&f,x,PROBE_LEVEL);
            if (f.effect.cooldown>previous_cooldown) ++hits;
            previous_cooldown=f.effect.cooldown;
        }
        assert(hits==sizeof(picks)/sizeof(*picks));
    }

    start(&f,1,0);
    f.port[SENS]=100;
    for (unsigned i=0;i<RATE;++i) {
        int32_t near_floor=(i&1 ? 1 : -1)*(i%193<96 ? 1950 : 2100);
        assert(process(&f,near_floor,PROBE_LEVEL)==0);
    }
}

static void follow(void)
{
    Fixture f;
    start(&f,0,0);
    f.port[ATTACK]=0;
    f.port[DECAY]=0;
    for (unsigned i=0;i<RATE;++i) {
        int32_t x=(int32_t)(700000*sin(2*3.141592653589793*30.87*i/RATE));
        int32_t y=process(&f,x,PROBE_LEVEL);
        if (i>RATE/40) assert(y==PROBE_LEVEL);
    }
    for (unsigned i=0;i<RATE/8;++i) {
        int32_t y=process(&f,0,PROBE_LEVEL);
        if (i>RATE/12) assert(y==0);
    }
    for (unsigned i=0;i<RATE/10;++i) assert(process(&f,0,PROBE_LEVEL)==0);

    int32_t low[2];
    for (unsigned sensitivity=0;sensitivity<=100;sensitivity+=100) {
        start(&f,0,0);
        f.port[ATTACK]=0;
        f.port[SENS]=sensitivity;
        for (unsigned i=0;i<RATE/10;++i) low[sensitivity/100]=process(&f,40000,PROBE_LEVEL);
    }
    assert(low[0]==0 && low[1]==PROBE_LEVEL);
}

static double response(int cutoff,int resonance,int hz,int detector)
{
    Fixture f;
    start(&f,0,1);
    f.port[ATTACK]=0;
    f.port[CUTOFF]=cutoff;
    f.port[RES]=resonance;
    double sum=0;
    for (int i=0;i<RATE;++i) {
        int32_t x=(int32_t)(PROBE_LEVEL*sin(2*3.141592653589793*hz*i/RATE));
        int32_t y=process(&f,detector,x);
        if (i>=RATE/2) sum+=(double)y*y;
    }
    return sqrt(sum/(RATE/4))/PROBE_LEVEL;
}

static void filter_response(void)
{
    // At 40 Hz, VOLUME is closed but FILTER has a unity low-frequency passband.
    assert(response(49,0,10,0)>.99);
    assert(response(49,0,40,0)>.69 && response(49,0,40,0)<.72);
    assert(response(49,0,400,0)<.012);
    assert(response(49,0,4500,400000)>.69 && response(49,0,4500,400000)<.72);
    assert(response(64,0,20000,400000)>.69 && response(64,0,20000,400000)<.72);
    assert(response(49,100,4500,400000)>3.1 && response(49,100,4500,400000)<3.3);

    Fixture f;
    start(&f,1,1);
    f.port[ATTACK]=f.port[DECAY]=0;
    f.port[CUTOFF]=64;
    f.port[RES]=100;
    uint32_t random=1;
    int32_t last=0;
    for (unsigned i=0;i<2*RATE;++i) {
        random=1664525u*random+1013904223u;
        int32_t x=(int)(random>>22)-512;
        int32_t peak=i%2400<64 ? 400000 : 0;
        f.port[CUTOFF]=(i/163&1) ? 64 : 56;
        int32_t y=process(&f,peak,x*1800);
        assert(abs(y)<4000000);
        last=y;
    }
    assert(abs(last)<200000);
    for (unsigned i=0;i<RATE;++i) last=process(&f,0,0);
    assert(last==0);
}

static void live_modes(void)
{
    Fixture f;
    start(&f,0,0);
    f.port[ATTACK]=0;
    int32_t last=0;
    for (unsigned i=0;i<RATE/6;++i) {
        if (i==3000) f.port[MODE]=1;
        if (i==7000) f.port[MODE]=0;
        int32_t y=process(&f,0,PROBE_LEVEL);
        assert(abs(y-last)<40000);
        last=y;
    }
    assert(last==0 && !f.effect.filter_ready);
    assert(f.port[CUTOFF]==49 && f.port[RES]==35);

    f.port[ENV]=1;
    process(&f,0,0);
    Fixture clean;
    start(&clean,1,0);
    clean.port[ATTACK]=0;
    f.port[LLFX_RESET]=1;
    for (unsigned i=0;i<1000;++i) {
        assert(process(&f,200000,PROBE_LEVEL)==process(&clean,200000,PROBE_LEVEL));
        f.port[LLFX_RESET]=0;
    }
}

int main(void)
{
    ad_times();
    low_b();
    follow();
    filter_response();
    live_modes();
    puts("PASS ENV SHAPER timings, retrigger, low B, stereo, RAW routing, FILTER response and live changes");
}
