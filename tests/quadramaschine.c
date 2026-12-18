// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/pedal-effects/quadramaschine/quadramaschine.c"

static Quad state;
static uint8_t port[LLFX_MIDI_PORT_BYTES];
static int32_t raw[32];

static void set(unsigned bit,unsigned width,unsigned value)
{
    uint8_t *p=port+LLFX_SNAPSHOT32_VALUES;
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
    memcpy(port+LLFX_SNAPSHOT32_RAW,&input,sizeof input);
    for (unsigned v=0;v<VOICES;++v) {
        unsigned b=FIRST_VOICE+v*VOICE_BITS;
        set(b+PITCH,6,24);
        set(b+DEGREE,5,14);
        set(b+DETUNE,7,50);
        set(b+PAN,4,7);
    }
}

static void check_shift(int poly)
{
    reset();
    set(ALGO,1,poly);
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PITCH,6,31);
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

static void check_delay_stopband(void)
{
    const unsigned delays[]={24000,48000};
    const unsigned frequencies[]={15000,7800};
    for (unsigned rate=0;rate<2;++rate) {
        LlfxMultirateDelay delay={0};
        llfx_delay_time(&delay,delays[rate]);
        double energy=0;
        for (unsigned n=0;n<delays[rate]+5800;++n) {
            float output=voice_tap(&delay).past;
            store_tap(&delay,.5f*sinf(n*(6.283185307f*frequencies[rate]/48000)));
            if (n>=delays[rate]+1000) energy+=(double)output*output;
        }
        assert(energy<4800*.125*1.e-5); // At least 50 dB suppression.
    }
}

static void check_alias_and_glide(void)
{
    reset();
    set(ALGO,1,1);
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PAN,4,0);
    set(FIRST_VOICE+PITCH,6,48);
    double energy=0;
    for (unsigned n=0;n<24000;++n) {
        int32_t sample=(int32_t)(2097152.f*sinf(n*(6.283185307f*10000/48000)));
        int32_t pcm[2]={sample,sample};
        llfx_process(&state,port,pcm,1);
        if (n>=12000) energy+=(double)pcm[0]*pcm[0];
    }
    // A +24 ST shift must suppress the 8 kHz fold of a 10 kHz carrier.
    assert(sqrt(energy/12000)<8388608*.001);
    set(FIRST_VOICE+PITCH,6,24);
    for (unsigned n=1;n<=1152;++n) {
        int32_t pcm[2]={0};
        llfx_process(&state,port,pcm,1);
        if (n==576) assert(fabsf(state.voice[0].ratio-2.5f)<.0001f);
    }
    assert(state.voice[0].ratio==1.f && !state.voice[0].glide_left);
}

static void check_unrelated_edit(void)
{
    reset();
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PITCH,6,31);
    // Warm up the period-aligned bass heads, then edit an unused SYNC division.
    for (unsigned n=0;n<24000;n+=8) {
        int32_t pcm[16];
        for (unsigned i=0;i<8;++i)
            raw[2*i]=raw[2*i+1]=pcm[2*i]=pcm[2*i+1]=(int32_t)(1800000.f*sinf((n+i)*.00539371f));
        llfx_process(&state,port,pcm,8);
    }
    assert(state.note==28 && state.voice[0].heads.offset[1]>500.f);
    static Quad original;
    original=state;
    uint8_t unchanged[sizeof port];
    memcpy(unchanged,port,sizeof port);
    set(FIRST_VOICE+TIME_DIV,5,8);
    for (unsigned n=0;n<4096;n+=8) {
        int32_t a[16],b[16];
        for (unsigned i=0;i<8;++i)
            raw[2*i]=raw[2*i+1]=a[2*i]=a[2*i+1]=(int32_t)(1800000.f*sinf((24000+n+i)*.00539371f));
        memcpy(b,a,sizeof a);
        llfx_process(&original,unchanged,a,8);
        llfx_process(&state,port,b,8);
        assert(!memcmp(a,b,sizeof a));
    }
}

static void check_volume_steps(void)
{
    const int32_t input=524288;
    for (unsigned voice=0;voice<VOICES;++voice) {
        for (int db=-56;db<=6;++db) {
            reset();
            unsigned base=FIRST_VOICE+voice*VOICE_BITS;
            set(base+VOL,6,(unsigned)(VOICE_UNITY+db));
            set(base+PAN,4,0);
            int32_t pcm[2]={input,input};
            llfx_process(&state,port,pcm,1);
            int32_t expected=(int32_t)(input*pow(10.0,db/20.0));
            assert(abs(pcm[0]-expected)<=4 && !pcm[1]);
        }
    }
}

static void check_wet(void)
{
    const unsigned levels[]={0,MIX_UNITY,MIX_UNITY+12};
    int32_t previous=0;
    for (unsigned j=0;j<sizeof levels/sizeof *levels;++j) {
        reset();
        set(DRY,6,MIX_UNITY);
        set(WET,7,levels[j]);
        for (unsigned i=0;i<VOICES;++i) {
            unsigned base=FIRST_VOICE+i*VOICE_BITS;
            set(base+VOL,6,VOICE_UNITY);
            set(base+PAN,4,i<2 ? 0 : 14);
        }
        int32_t pcm[2]={120000,80000};
        llfx_process(&state,port,pcm,1);
        int32_t wet=j==0 ? 0 : j==1 ? 200000 : (int32_t)(200000*powf(10.f,.6f));
        assert(abs(pcm[0]-(120000+wet))<=8 && abs(pcm[1]-(80000+wet))<=8);
        previous=pcm[0];
    }

    // Muting WET fades both channels while the dry stereo signal stays live.
    set(WET,7,0);
    for (unsigned i=0;i<2048;++i) {
        int32_t pcm[2]={120000,80000};
        llfx_process(&state,port,pcm,1);
        assert(abs(previous-pcm[0])<10000 && abs(pcm[0]-pcm[1]-40000)<=1);
        previous=pcm[0];
    }
    assert(previous==120000);
    puts("PASS common WET from mute to +12 dB, all four voices and independent DRY");
}

static void check_drive(void)
{
    const unsigned knobs[]={0,25,50,75,100};
    const int db[]={0,-3,-9,-15,-20};
    const float pre_octaves[]={0.f,.875f,2.5f,4.875f,8.f};
    for (unsigned i=0;i<5;++i) {
        reset();
        set(DRIVE,7,knobs[i]);
        set(DRY,6,MIX_UNITY);
        set(FIRST_VOICE+VOL,6,VOICE_UNITY-12);
        set(FIRST_VOICE+PAN,4,0);
        // Input is mono 0.125 FS. Right is dry-only. Clip the voice before VOL.
        for (int sign=-1;sign<=1;sign+=2) {
            int32_t x=sign*1048576, pcm[2]={x,x};
            llfx_process(&state,port,pcm,1);
            float gain=powf(10.f,db[i]/20.f);
            float wet=fminf(.125f*exp2f(pre_octaves[i]),1.f)*gain_db(45,VOICE_UNITY);
            assert(abs(pcm[0]-(int32_t)(sign*(.125f+wet)*gain*8388608.f))<48);
            assert(abs(pcm[1]-(int32_t)(x*gain))<16);
        }
    }

    reset();
    set(FIRST_VOICE+VOL,6,VOICE_UNITY);
    set(FIRST_VOICE+PAN,4,0);
    int32_t wave[2]={1048576,1048576};
    llfx_process(&state,port,wave,1);
    set(DRIVE,7,100);
    for (unsigned i=0;i<DRIVE_RAMP_FRAMES;++i) {
        wave[0]=wave[1]=1048576;
        llfx_process(&state,port,wave,1);
        assert(wave[0]<4000000 && !wave[1]);
    }
    assert(abs(wave[0]-838861)<8);

    reset();
    set(DRY,6,MIX_UNITY);
    int32_t previous=1048576;
    for (unsigned n=0;n<600;++n) {
        if (n==8) set(DRIVE,7,100);
        if (n==300) set(DRIVE,7,0);
        int32_t pcm[2]={1048576,-1048576};
        llfx_process(&state,port,pcm,1);
        assert(abs(pcm[0]-previous)<10200 && pcm[0]==-pcm[1]);
        previous=pcm[0];
    }
    assert(previous==1048576 && !state.ramp_left);

    // Nonlinearity never enters either the delay line or the pitch return.
    static Quad clean;
    reset();
    set(FIRST_VOICE+VOL,6,VOICE_UNITY);
    set(FIRST_VOICE+TIME_MS,8,1);
    set(FIRST_VOICE+FB,7,95);
    for (unsigned n=0;n<8192;n+=8) {
        int32_t a[16],b[16];
        for (unsigned i=0;i<16;++i) a[i]=b[i]=(n%96 ? 200000 : 1000000);
        set(DRIVE,7,0);
        llfx_process(&clean,port,a,8);
        set(DRIVE,7,100);
        llfx_process(&state,port,b,8);
        assert(clean.voice[0].previous==state.voice[0].previous);
    }
    assert(!memcmp(&clean.voice[0].delay,&state.voice[0].delay,sizeof clean.voice[0].delay));
    puts("PASS per-voice DRIVE before volume, master compensation, live ramps and isolated feedback");
}

int main(void)
{
    check_shift(0);
    check_shift(1);
    check_alias_and_glide();
    check_delay_stopband();
    check_unrelated_edit();
    check_volume_steps();
    check_wet();
    check_drive();
    int32_t pcm[32];
    reset();
    set(DRY,6,61);
    for (unsigned i=0;i<32;++i) pcm[i]=(int32_t)i*12933-12344;
    llfx_process(&state,port,pcm,16);
    for (unsigned i=0;i<32;++i) assert(pcm[i]==(int32_t)i*12933-12344);

    // Each repeat stays panned with its own voice.
    reset();
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PAN,4,0);
    set(FIRST_VOICE+TIME_MS,8,1);
    set(FIRST_VOICE+FB,7,50);
    for (unsigned n=0;n<800;++n) {
        pcm[0]=pcm[1]=n==0 ? 1048576 : 0;
        llfx_process(&state,port,pcm,1);
        if (n==96) assert(pcm[0]==1048576 && !pcm[1]);
        if (n==192) assert(pcm[0]==524288 && !pcm[1]);
        if (n==288) assert(!pcm[1] && pcm[0]==262144);
        if (n%96) assert(!pcm[0] && !pcm[1]);
    }

    // Zero-time unison is direct, including at the largest feedback setting.
    reset();
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PAN,4,0);
    set(FIRST_VOICE+FB,7,95);
    for (unsigned i=0;i<64;++i) {
        pcm[0]=pcm[1]=i ? 0 : 1048576;
        llfx_process(&state,port,pcm,1);
        assert(pcm[0]==(i ? 0 : 1048576) && !pcm[1] && !state.voice[0].delay.age && !state.voice[0].private_age);
    }

    reset();
    set(MODE,1,1);
    set(SCALE,4,0);
    set(FIRST_VOICE+VOL,6,45);
    set(FIRST_VOICE+DEGREE,5,16);
    for (unsigned n=0;n<24000;n+=8) {
        for (unsigned i=0;i<8;++i) {
            // Bass E1 fed through RAW INPUT. E in C major harmonizes to G.
            raw[2*i]=raw[2*i+1]=(int32_t)(1000000.f*sinf((n+i)*.00539371f));
            pcm[2*i]=pcm[2*i+1]=0;
        }
        llfx_process(&state,port,pcm,8);
        for (unsigned i=0;i<16;++i) assert(!pcm[i]); // RAW never leaks into wet.
    }
    assert(state.note==28 && degree_shift(&state,2)==3);
    assert(fabsf(state.voice[0].ratio-exp2f(3.f/12.f))<.001f);
    // A missing RAW pointer and unvoiced RAW hops both hold the last note.
    memset(raw,0,sizeof raw);
    for (unsigned i=0;i<2400;++i) llfx_process(&state,port,pcm,8);
    assert(state.note==28 && fabsf(state.width_target-state.period)<.01f);
    memset(port+LLFX_SNAPSHOT32_RAW,0,sizeof(const int32_t *));
    llfx_process(&state,port,pcm,8);
    assert(state.note==28 && state.diatonic && degree_shift(&state,2)==3);
    set(MODE,1,0);
    set(ALGO,1,1);
    llfx_process(&state,port,pcm,8);
    assert(!state.tracking && !state.diatonic);

    const uint8_t *p=llfx_parameter_data(port);
    const unsigned positions[]={0,124,125,126,174,175,176,224,225};
    const unsigned millis[]={0,248,250,255,495,500,510,990,1000};
    for (unsigned i=0;i<sizeof millis/sizeof *millis;++i)
        assert(time_frames(p,positions[i],0,24000)==48*millis[i]);
    set(SYNC,1,1);
    assert(time_frames(p,0,7,24000)==8000);
    assert(time_frames(p,0,8,24000)==12000);
    assert(time_frames(p,0,9,12000)==9000);
    assert(time_frames(p,0,9,24000)==18000);
    assert(time_frames(p,0,16,96000)==384000);
    reset();
    // A whole note at 120 BPM is clamped to 1 s. The voice stays audible.
    set(SYNC,1,1);
    set(FIRST_VOICE+VOL,6,57);
    set(FIRST_VOICE+PAN,4,0);
    set(FIRST_VOICE+TIME_DIV,5,16);
    for (unsigned i=0;i<49000;++i) {
        pcm[0]=pcm[1]=1048576;
        llfx_process(&state,port,pcm,1);
    }
    assert(state.limited==1 && state.voice[0].delay.shift==2);
    assert(abs(pcm[0]-1048576)<1500 && !pcm[1]);

    puts("PASS isolated pitch, stereo dry, direct bypass, voice feedback, 1 dB VOL, RAW tracking and SYNC");
}
