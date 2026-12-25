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
    const double notes[]={30.87,41.2,61.74,73.42,82.41,110.,220.,440.};
    const int shifts[]={-12,-7,-5,-2,-1,1,2,7,12};
    for (int mode=0;mode<=1;++mode) for (unsigned n=mode ? 0 : 2;n<8;++n)
    for (unsigned j=0;j<9;++j) {
        Transpose s={0};
        uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={12+shifts[j],100,12,100,100,mode};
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

static void signal8(int32_t *pcm, int t)
{
    for (int i=0; i<8; ++i) {
        double a=6.283185307179586*(t+i)/48000.;
        pcm[2*i]=pcm[2*i+1]=(int)(1100000*sin(82.41*a)+580000*sin(123.47*a)+370000*sin(220*a));
    }
}

static void continuous(void)
{
    // Branch every 20 ms from a continuous three-tone input. Count
    // reactions within 16 and 22 ms without resetting the reference voice.
    int within22=0;
    for (int down=1; down<=7; ++down) {
        Transpose s={0};
        uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={12-down,0,12,100,100};
        int within16=0;
        for (int t=0; t<4800+100*960; t+=8) {
            if (t>=4800 && t%960==0) {
                Transpose live=s, muted=s;
                int lag=0;
                for (; lag<1056; lag+=8) {
                    int32_t x[16], z[16]={0};
                    signal8(x,t+lag);
                    llfx_process(&live,p,x,8);
                    llfx_process(&muted,p,z,8);
                    int i=0;
                    while (i<8 && abs(x[2*i]-z[2*i])<=167772) ++i;
                    if (i<8) { lag+=i; break; }
                }
                within16+=lag<768;
                within22+=lag<1056;
            }
            int32_t x[16];
            signal8(x,t);
            llfx_process(&s,p,x,8);
        }
        assert(within16>=51); // median per interval
    }
    assert(within22>=630); // P90 over all 700 probes
}

static void transitions(void)
{
    Transpose s={0};
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={10,0,12,100,100};
    int last=0;
    for (int t=0; t<48000; t+=8) {
        if (t==8000 || t==16000 || t==16024 || t==18000) p[MODE]^=1;
        if (t==20000) p[SHIFT]=0;
        if (t==24000) p[SHIFT]=12;
        if (t==28000) p[SHIFT]=19;
        if (t==36000) p[SHIFT]=7;
        int32_t x[16], dry[16];
        signal8(x,t);
        memcpy(dry,x,sizeof x);
        llfx_process(&s,p,x,8);
        if (t>=24064 && t<28000) assert(!memcmp(x,dry,sizeof x));
        for (int i=0; i<16; i+=2) {
            assert(abs(x[i]-last)<160000);
            last=x[i];
        }
    }
}

static void short_mute(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={10,0,12,100,100};
    int fast=0, deferred=0;
    Transpose s={0};
    for (int t=0; t<48000; t+=8) {
        int32_t x[16];
        signal8(x,t);
        llfx_process(&s,p,x,8);
        if (t>=4800 && t%480==0) {
            Transpose z=s;
            silence(&z,p,75); // 12.5 ms
            int ringing=z.settled<48;
            int32_t hit[16]={1800000,1800000};
            llfx_process(&z,p,hit,8);
            if (z.starting) {
                assert(!ringing && hit[6]>0);
                ++fast;
            } else if (ringing) ++deferred;
        }
    }
    assert(fast && deferred);
}

int main(void)
{
    intervals(); endpoints(); bursts(); detune(); sustain(); continuous(); transitions(); short_mute();
    puts("PASS TRANSPOSE grid, dry, gain, RAW mute, onsets, re-enable, pitch, continuous response, edits and short mutes");
}
