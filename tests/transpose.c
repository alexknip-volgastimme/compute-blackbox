// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/pedal-effects/transpose.c"

static void silence(Transpose *s, uint8_t *p, unsigned blocks)
{
    while (blocks--) {
        int32_t pcm[16]={0};
        llfx_process(s,p,pcm,8);
    }
}

static void intervals(void)
{
    // Every cent on the full grid, including equivalent encodings of unity.
    Transpose s={0};
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={0,0,12,100,0};
    for (int st=-12; st<=12; ++st) {
        for (int ct=-100; ct<=100; ++ct) {
            p[SHIFT]=st+12; p[DETUNE]=ct+100;
            silence(&s,p,8);
            double error=1200*log2(s.ratio.value)-100*st-ct;
            assert(fabs(error)<.01 && !s.ratio.left);
            assert(s.mix.value==(100*st+ct ? 1.f : 0.f));
        }
    }
}

static void endpoints(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={12,100,12,100,100};
    const int32_t input[16]={-23456789,26456789,8388607,-8388608,5,7};
    int32_t pcm[16], raw[16];
    const int32_t *di=raw;
    memcpy(p+LLFX_RAW_INPUT_OFFSET,&di,sizeof di);
    for (int i=0;i<16;++i) raw[i]=0x5a700000;
    Transpose s={0};
    memcpy(pcm,input,sizeof pcm);
    llfx_process(&s,p,pcm,8);
    assert(!memcmp(pcm,input,sizeof pcm));
    p[MIX]=0; p[SHIFT]=10;
    memcpy(pcm,input,sizeof pcm);
    llfx_process(&s,p,pcm,8);
    assert(!memcmp(pcm,input,sizeof pcm));
    for (int db=-12;db<=6;++db) {
        p[VOLUME]=db+12;
        silence(&s,p,8);
        memcpy(pcm,input,sizeof pcm);
        llfx_process(&s,p,pcm,8);
        assert(fabs(pcm[2]/8388607.0-pow(10,db/20.))<1e-5);
    }
    memset(&s,0,sizeof s);
    p[VOLUME]=12; p[MIX]=100;
    memset(pcm,0,sizeof pcm);
    llfx_process(&s,p,pcm,8);
    assert(s.pick.fast>0.f);
    for (int i=0;i<16;++i) assert(!pcm[i]); // Gate closed with loud RAW
}

static void bursts(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={10,0,12,100,100};
    for (int a=0;a<=100;a+=50) {
        Transpose s={0};
        p[ATTACK]=a;
        silence(&s,p,600);
        int32_t pcm[16]={4194304,4194304};
        llfx_process(&s,p,pcm,8);
        assert((pcm[0]>0)==(a>0));
        assert(pcm[6]>0 && s.starting);
        for (int k=0;k<1100;++k) {
            memset(pcm,0,sizeof pcm);
            llfx_process(&s,p,pcm,8);
            for (int i=0;i<16;++i) assert(!pcm[i]); // no second tap
        }
    }
    const int off[]={ATTACK,MIX,SHIFT};
    for (unsigned j=0;j<3;++j) {
        Transpose s={0};
        silence(&s,p,1);
        unsigned saved=p[off[j]];
        p[off[j]]=off[j]==SHIFT ? 12 : 0;
        silence(&s,p,7);
        int32_t pcm[16]={0};
        pcm[12]=pcm[13]=pcm[14]=pcm[15]=8388607;
        llfx_process(&s,p,pcm,8);
        silence(&s,p,1024);
        assert(!s.pick.active && !s.pick.decay && !s.pick.hp.z1 && !s.pick.hp.z2);
        p[off[j]]=saved;
        memset(pcm,0,sizeof pcm);
        llfx_process(&s,p,pcm,8);
        for (int i=0;i<16;++i) assert(!pcm[i]);
    }
}

static void detune(void)
{
    for (int ct=-7;ct<=7;ct+=14) {
        Transpose wet={0}, mixed={0};
        uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={12,50,12,100,100+ct};
        long long difference=0;
        for (int t=0;t<48000;t+=8) {
            int32_t x[16], y[16], z[16];
            for (int i=0;i<8;++i)
                x[2*i]=x[2*i+1]=(int)(1200000*sin(440.*6.283185307179586*(t+i)/48000));
            memcpy(y,x,sizeof x);
            memcpy(z,x,sizeof x);
            p[MIX]=100;
            llfx_process(&wet,p,y,8);
            p[MIX]=50;
            llfx_process(&mixed,p,z,8);
            for (int i=0;i<16;++i) {
                assert(abs(2*z[i]-x[i]-y[i])<=2);
                difference+=abs(y[i]-x[i]);
            }
        }
        assert(difference>1000000000);
    }
}

static void sustain(void)
{
    // Compare the wet fundamental and original on bass, guitar and the upward octave.
    const double notes[]={30.87,41.2,110.,440.};
    const int shifts[]={-12,-7,-5,-2,-1,1,2,7,12};
    for (unsigned n=0;n<4;++n) for (unsigned j=0;j<9;++j) {
        Transpose s={0};
        uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={12+shifts[j],100,12,100,100};
        double w=notes[n]*6.283185307179586/48000, out=w*exp2(shifts[j]/12.);
        double re=0,im=0,dry_re=0,dry_im=0;
        for (int t=0;t<96000;t+=8) {
            int32_t pcm[16];
            for (int i=0;i<8;++i) pcm[2*i]=pcm[2*i+1]=(int)(1200000*sin(w*(t+i)));
            llfx_process(&s,p,pcm,8);
            if (t<12000) continue;
            for (int i=0;i<8;++i) {
                double x=pcm[2*i]/1200000.;
                re+=x*cos(out*(t+i)); im+=x*sin(out*(t+i));
                dry_re+=x*cos(w*(t+i)); dry_im+=x*sin(w*(t+i));
            }
        }
        assert(hypot(re,im)>30000 && hypot(dry_re,dry_im)<.15*hypot(re,im));
    }
}

int main(void)
{
    intervals(); endpoints(); bursts(); detune(); sustain();
    puts("PASS TRANSPOSE grid, dry, gain, RAW mute, onsets, re-enable and bass/guitar pitch");
}
