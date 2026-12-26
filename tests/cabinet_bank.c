// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/pedal-effects/cabinet/cabinet.c"

static void choose(uint8_t *p, unsigned i)
{
    p[0]=i<48 ? i/6 : i<49 ? 2 : 8+(i-49)/3;
    p[1]=i<48 ? i%6 : 6;
    p[11]=i<49 ? 0 : (i-49)%3;
}

static void check(const State *s)
{
    for (unsigned j=0; j<s->count; ++j) {
        Poles k=s->poles[j];
        assert(isfinite(k.b0) && fabsf(k.a2)<1 && fabsf(k.a1)<1+k.a2);
        assert(isfinite(s->memory[j].z1) && isfinite(s->memory[j].z2));
        if (j==AP) assert(fabsf(k.b0+1.f-k.a2)<2e-7f);
    }
}

static void impulse(unsigned i, unsigned shift)
{
    State s={0};
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={[5]=100, [10]=shift};
    choose(p, i);
    int32_t x[16]={1<<20, 1<<20};
    llfx_process(&s,p,x,8);
    assert(s.model==i+1 && s.room_index==(p[0]<8 ? p[0] : p[0]-8u) && s.shift==shift);
    assert(s.count==12+!!(bank.models[i].section[0]>>21));
    assert(x[0] && x[0]==x[1]);
    check(&s);
    // Inspect the float path before any bus clipping or NaN sanitization.
    for (unsigned n=8; n<24000; n+=8) {
        float block[8]={0};
        cabinet(&s,block,8);
        for (unsigned j=0; j<8; ++j) {
            float y=block[j]*s.gain;
            assert(isfinite(y) && fabsf(y)<LLFX_BUS_FS);
            if (n>=23000) assert(fabsf(y)<1.f);
        }
    }
    check(&s);
}

static void automation(void)
{
    State s={0};
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={0,0,100,10,100,200,0,200,100,100,50};
    for (unsigned i=0; i<PROFILES; ++i) {
        choose(p,i);
        for (unsigned b=0; b<1000; ++b) {
            p[10]=b<700 ? (b*37)%101 : 100;
            p[12]=b<700 ? 5*((b*17)%51) : 250;
            p[6]=b%3;
            int32_t x[16];
            for (unsigned j=0; j<16; ++j) x[j]=(j+b)%5 ? LLFX_BUS_FS-1 : -LLFX_BUS_FS;
            llfx_process(&s,p,x,8);
            for (unsigned j=0; j<16; ++j) {
                assert(x[j]>=-LLFX_BUS_FS && x[j]<LLFX_BUS_FS);
                if (p[6]==2 && !(j&1)) assert(x[j]==0);
            }
            assert(isfinite(s.integrator));
            check(&s);
        }
        assert(s.cut==250);
        assert(s.model==i+1 && s.fade==1.f && s.shift==100 && !s.next_section);
        for (unsigned j=0; j<s.count; ++j) {
            assert(fabsf(s.ratio-sqrtf(2.f))<.00001f);
            Poles expected;
            section(&expected,&bank.models[i],j,s.ratio);
            assert(!memcmp(&s.poles[j],&expected,sizeof expected));
        }
        for (unsigned b=0; b<4800; ++b) {
            if (b==4000) p[12]=0;
            int32_t x[16]={0};
            llfx_process(&s,p,x,8);
            if (b>4700) for (unsigned j=0;j<16;++j) assert(abs(x[j])<=1);
        }
        assert(!s.cut && s.integrator==0.f);
    }
}

int main(void)
{
    for (unsigned i=0; i<PROFILES; ++i)
        for (unsigned shift=0; shift<=100; ++shift)
            impulse(i,shift);
    automation();
    puts("PASS CABINET v5 58 profiles x 101 shifts, automation, headroom and decay");
}
