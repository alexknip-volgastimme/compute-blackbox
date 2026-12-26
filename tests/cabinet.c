// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/pedal-effects/cabinet/cabinet.c"

enum { N=4096 };
static int32_t dry[2*N], test[2*N], wide[2*N];

static void impulse(int32_t *buffer, uint8_t *params, unsigned block)
{
    State state={0};
    memset(buffer,0,2*N*sizeof(int32_t));
    buffer[0]=buffer[1]=1<<20;
    for (unsigned i=0; i<N; i+=block)
        llfx_process(&state,params,buffer+2*i,block);
    for (unsigned i=0; i<SECTIONS; ++i) {
        Poles k=state.poles[i];
        assert(fabsf(k.a2)<1 && fabsf(k.a1)<1+k.a2);
    }
}

static double magnitude(const int32_t *buffer, double hz)
{
    double re=0, im=0;
    for (unsigned i=0; i<N; ++i) {
        double phase=6.283185307179586*hz*i/48000;
        re+=buffer[2*i]*cos(phase);
        im-=buffer[2*i]*sin(phase);
    }
    return hypot(re,im);
}

static void check_tone(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={[10]=50};
    p[5]=100;
    impulse(dry,p,8);
    for (unsigned depth=50; depth<=100; depth+=50) {
        p[8]=depth;
        p[9]=0;
        impulse(test,p,8);
        double high=20*log10(magnitude(test,12876)/magnitude(dry,12876));
        double mid=20*log10(magnitude(test,2618)/magnitude(dry,2618));
        assert(fabs(high-.117*depth)<.25 && fabs(mid+.0634*depth)<.4);
        p[8]=0;
        p[9]=depth;
        impulse(test,p,16);
        double bass=20*log10(magnitude(test,73)/magnitude(dry,73));
        assert(fabs(bass-.1125*depth)<.15);
    }
    p[8]=100;
    impulse(test,p,8);
    impulse(wide,p,16);
    assert(!memcmp(test,wide,sizeof test));
}

static void check_dry_mix(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={[10]=50};
    int32_t raw[2*N], input[2*N];
    const int32_t *source=raw;
    memcpy(p+LLFX_RAW_INPUT_OFFSET,&source,sizeof source);
    for (unsigned i=0; i<N; ++i) {
        input[2*i]=(int32_t)(i%19)*4096-32768;
        input[2*i+1]=16384-(int32_t)(i%23)*8192;
        raw[2*i]=524288+(int32_t)i*256;
    }

    p[3]=3;
    p[4]=100;
    for (unsigned mode=0; mode<=2; ++mode) {
        p[6]=mode;
        for (unsigned room=0; room<=100; room+=100) {
            p[2]=room;
            p[5]=85;
            p[7]=0;
            State baseline={0};
            memcpy(test,input,sizeof test);
            for (unsigned i=0; i<N; i+=8)
                llfx_process(&baseline,p,test+2*i,8);

            for (unsigned mix=50; mix<=200; mix*=2) {
                State state={0};
                p[7]=mix;
                memcpy(wide,input,sizeof wide);
                for (unsigned i=0; i<N; i+=8)
                    llfx_process(&state,p,wide+2*i,8);
                for (unsigned i=0; i<2*N; ++i) {
                    if (mode && !(i&1)) assert(wide[i]==test[i]);
                    else assert(abs(wide[i]-test[i]-(int)(mix*.01f*input[i]))<=1);
                }
            }
        }
    }

    // At 100% and zero cabinet volume, retain the two input channels.
    p[2]=p[5]=p[6]=0;
    p[8]=p[9]=100;
    p[7]=100;
    State direct={0};
    int32_t y[2]={LLFX_FS,-(LLFX_FS/2)};
    llfx_process(&direct,p,y,1);
    assert(y[0]==LLFX_FS && y[1]==-(LLFX_FS/2));
    p[7]=200;
    y[0]=LLFX_BUS_FS-16; y[1]=-(LLFX_BUS_FS-16);
    llfx_process(&direct,p,y,1);
    assert(y[0]==LLFX_BUS_FS-1 && y[1]==-LLFX_BUS_FS);
}

static void check_cut(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={[5]=100, [10]=50};
    // Measure the ratio to the exact same mic with the low cut bypassed.
    for (unsigned cab=0; cab<11; ++cab) {
        p[0]=cab;
        p[12]=0;
        impulse(dry,p,8);
        for (unsigned cut=50; cut<=250; cut+=50) {
            p[12]=cut;
            impulse(test,p,8);
            for (unsigned f=50; f<=1000; f*=2) {
                double measured=20*log10(magnitude(test,f)/magnitude(dry,f));
                double expected=-10*log10(1+(double)cut*cut/(f*f));
                assert(fabs(measured-expected)<.12 && measured<.03);
            }
            impulse(wide,p,16);
            assert(!memcmp(wide,test,sizeof test));
        }
    }
}

int main(void)
{
    uint8_t p[LLFX_RAW_INPUT_PORT_BYTES]={[10]=50};
    p[5]=100;
    for (unsigned cab=0; cab<8; ++cab) {
        p[0]=cab;
        for (unsigned mic=0; mic<7; ++mic) {
            p[1]=mic;
            impulse(test,p,8);
            if (!mic) memcpy(dry,test,sizeof dry);
            int fallback=mic==6 && cab!=2;
            assert((memcmp(dry,test,sizeof dry)==0)==(!mic || fallback));
            assert(test[0]!=0);
            for (unsigned i=0; i<N; ++i)
                assert(test[2*i]==test[2*i+1] && abs(test[2*i])<LLFX_FS);
        }
    }

    p[0]=p[1]=0;
    impulse(dry,p,8);
    p[4]=100;
    impulse(test,p,16);
    assert(!memcmp(dry,test,sizeof dry));
    p[2]=100;
    impulse(wide,p,8);
    p[3]=10;
    impulse(test,p,16);
    int stereo=0;
    for (unsigned i=0; i<2*N; ++i) {
        int reflection=i<960 ? 0 : wide[i-960]-dry[i-960];
        assert(abs(test[i]-dry[i]-reflection)<=2);
        if (test[i]!=test[i^1]) stereo=1;
    }
    assert(stereo);
    p[2]=35;
    impulse(wide,p,8);
    impulse(test,p,16);
    assert(!memcmp(wide,test,sizeof wide));
    p[4]=0;
    impulse(test,p,8);
    for (unsigned i=0; i<N; ++i) {
        assert(test[2*i]==test[2*i+1]);
        assert(abs(test[2*i]-(wide[2*i]+wide[2*i+1])/2)<=2);
    }

    int32_t raw[32]={0}, signal[32]={0};
    const int32_t *source=raw;
    memcpy(p+LLFX_RAW_INPUT_OFFSET,&source,sizeof source);
    for (unsigned mode=1; mode<=2; ++mode) {
        State state={0};
        p[6]=mode;
        raw[0]=123; signal[0]=-555;
        llfx_process(&state,p,signal,16);
        assert(signal[0]==(mode==1 ? -555 : 123));
    }

    // Changing the model under load must not leak the old room on re-enable.
    State state={0};
    p[6]=0;
    for (unsigned b=0; b<500; ++b) {
        p[0]=(b/37)%8; p[1]=(b/29)%7; p[2]=b<250 ? 100 : 0;
        p[3]=b%11;
        for (unsigned i=0; i<32; ++i) signal[i]=b<250 ? (int)(i*32767)-500000 : 0;
        llfx_process(&state,p,signal,16);
        for (unsigned i=0; i<32; ++i) assert(abs(signal[i])<LLFX_FS);
    }
    assert(!state.room.clock && !state.room.valid);
    p[2]=100;
    for (unsigned b=0; b<180; ++b) {
        memset(signal,0,sizeof signal);
        llfx_process(&state,p,signal,16);
        for (unsigned i=0; i<32; ++i) assert(abs(signal[i])<=1);
    }
    for (int i=1; i<LLFX_BUS_FS; i=2*i+1) {
        float a=read_room(store_room(i));
        assert(a==-read_room(store_room(-i)) && fabsf(a-i)<=1+i*.0003f);
    }
    // A rapid reversal must finish at the original tuning without drift.
    State sweep={0};
    uint8_t knobs[LLFX_RAW_INPUT_PORT_BYTES]={[5]=100,[10]=50};
    llfx_process(&sweep,knobs,signal,8);
    Poles original[SECTIONS];
    memcpy(original,sweep.poles,sizeof original);
    for (unsigned i=0; i<500; ++i) {
        knobs[10]=i<120 ? 0 : i<360 ? 100 : 50;
        memset(signal,0,sizeof signal);
        llfx_process(&sweep,knobs,signal,8);
        if (i==119) assert(sweep.poles[1].b0<original[1].b0);
        if (i==359) assert(sweep.poles[1].b0>original[1].b0);
    }
    assert(!memcmp(original,sweep.poles,sizeof original));
    check_cut();
    check_tone();
    check_dry_mix();
}
