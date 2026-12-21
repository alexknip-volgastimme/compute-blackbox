// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "../modules/pedal-effects/pitschmaschine/pitschmaschine.c"

#define llfx_process poly_pitch_reference
#include "../modules/pedal-effects/poly-pitch-st.c"
#undef llfx_process

static Machine machine;
static uint8_t package[16384], port[LLFX_SNAPSHOT32_PATTERNS+sizeof(void *)];
static int32_t pcm[32];
static unsigned dma;

static void set(unsigned field,unsigned value)
{
    const uint8_t *d=package+68+24*field;
    for (unsigned i=0;i<d[21];++i) {
        unsigned bit=d[20]+i, mask=1u<<(bit%8);
        uint8_t *v=port+LLFX_SEQUENCE_VALUES+bit/8;
        *v=(*v & ~mask) | ((value>>i & 1u) ? mask : 0);
    }
}
static void run(unsigned frames)
{
    while (frames) {
        unsigned n=frames<dma ? frames : dma;
        llfx_process(&machine,port,pcm,n);
        frames-=n;
    }
}
static void check(unsigned size)
{
    dma=size;
    memset(&machine,0,sizeof machine);
    memset(port,0,LLFX_SNAPSHOT32_PATTERNS);
    for (unsigned i=0;i<package[32];++i) {
        const uint8_t *d=package+68+24*i;
        set(i,d[16]+256*d[17]);
    }
    const float sixteenth=5760; // 125 BPM
    memcpy(port+LLFX_SYNC_FRAMES,&sixteenth,4);
    run(5760);
    assert(machine.position==0 && machine.pitch==-12 && machine.playhead==1);
    run(1); assert(machine.position==1 && machine.pitch==0 && machine.playhead==2);
    // Keep the remaining fraction across a real-time BPM change.
    run(2879);
    const float slower=11520;
    memcpy(port+LLFX_SYNC_FRAMES,&slower,4);
    run(5760); assert(machine.position==1);
    run(1); assert(machine.position==2 && machine.pitch==12);
    set(13,1); set(14,3); // reverse and truncate
    ++port[LLFX_RETRIG_SEQ];
    run(1); assert(machine.position==2);
    run(11520); assert(machine.position==1);
    set(13,2); ++port[LLFX_RETRIG_SEQ];
    run(1); assert(!machine.position);
    for (unsigned i=0;i<6;++i) {
        unsigned positions[]={1,2,1,0,1,2};
        run(11520); assert(machine.position==positions[i]);
    }
    // Local right press is independent of RETRIG, MOMENTARY and global phase.
    set(5,0); set(7,1); set(3,100); ++port[LLFX_FOOT_PRESSES];
    run(1); assert(!machine.position);
    run(3000); assert(machine.position==1);
    set(0,0); set(6,2); set(34,2); set(7,0); set(15,48); set(16,100);
    port[LLFX_FOOT_HELD]=1; ++port[LLFX_FOOT_PRESSES]; run(2400);
    assert(machine.gliss.value>11.9f && machine.gliss.value<12.1f);
    run(2400); assert(machine.gliss.value==24);
    port[LLFX_FOOT_HELD]=0; run(479); assert(machine.gliss.value>0); run(1); assert(machine.gliss.value==0);
    set(0,2); port[LLFX_FOOT_HELD]=1; run(4800); assert(machine.gliss.value==0); port[LLFX_FOOT_HELD]=0;
    set(0,1); set(1,0); set(2,48); set(8,10);
    run(480); assert(machine.pitch==-24);
    run(3000); assert(machine.pitch==24);
    set(0,3); set(1,29); set(2,22); set(8,0);
    unsigned seen=0;
    for (unsigned i=0;i<100;++i) {
        run(3000);
        int pitch=(int)machine.pitch;
        assert(machine.pitch==pitch && pitch>=-2 && pitch<=5);
        seen|=1u<<(pitch+2);
    }
    assert(seen==255);
    set(0,0); set(1,24); set(6,1); set(9,100);
    run(64);
    for (unsigned k=0;k<32;++k) pcm[k]=3456789-(int)k*12345;
    int32_t original[32]; memcpy(original,pcm,sizeof pcm);
    run(dma); assert(!memcmp(original,pcm,sizeof pcm));
    set(9,0); port[LLFX_FOOT_HELD]=1; run(64);
    memcpy(pcm,original,sizeof pcm);
    run(dma);
    for (unsigned i=0;i<dma;++i) {
        float mean=.5f*(original[2*i]+original[2*i+1]);
        assert(pcm[2*i]==pcm[2*i+1] && fabsf(pcm[2*i]-mean)<=1.f);
    } // wet-only unison is mono
    set(10,100); set(11,0); // dry-only remains stereo, even while engaged
    memcpy(pcm,original,sizeof pcm);
    run(dma); assert(!memcmp(original,pcm,sizeof pcm));
    set(10,0); set(11,100);
    set(1,48); set(9,100); run(1024);
    port[LLFX_FOOT_HELD]=0; run(1);
    assert(!machine.valid);
    memset(pcm,0,sizeof pcm);
    port[LLFX_FOOT_HELD]=1; run(dma);
    for (unsigned i=0;i<2*dma;++i) assert(!pcm[i]); // even a rapid re-press has no tail
}
static void attack_chord(unsigned size)
{
    dma=size;
    memset(&machine,0,sizeof machine);
    memset(port,0,LLFX_SNAPSHOT32_PATTERNS);
    for (unsigned i=0;i<package[32];++i) {
        const uint8_t *d=package+68+24*i;
        set(i,d[16]+256*d[17]);
    }
    set(3,100); // 16 Hz, one step every 3000 samples
    memset(pcm,0,sizeof pcm);
    run(6001); assert(machine.position==2);
    // A chord in the right channel alone must trigger the shared detector.
    for (unsigned at=0;at<12000;at+=dma) {
        for (unsigned i=0;i<dma;++i) {
            double t=(at+i)*6.28318530718/48000.;
            pcm[2*i]=0;
            pcm[2*i+1]=(int)(1100000*cos(220*t)+900000*cos(330*t)+700000*cos(440*t));
        }
        port[LLFX_INPUT_ATTACK]=at ? 255 : 1;
        run(dma);
        assert(machine.position==(at+dma-1)/3000);
    }
    memset(pcm,0,sizeof pcm);
    for (unsigned i=0;i<6000;i+=dma) {
        memset(pcm,0,sizeof pcm); run(dma);
    }
    assert(machine.position==5);
    port[LLFX_INPUT_ATTACK]=255;
    pcm[0]=1000000; run(1); assert(machine.position==6); // hot upstream effect, quiet guitar
    memset(pcm,0,sizeof pcm);
    port[LLFX_INPUT_ATTACK]=dma;
    run(dma); assert(machine.position==0 && machine.remaining==2999);
    port[LLFX_INPUT_ATTACK]=0;
    set(5,2); // TAP only
    for (unsigned i=0;i<6000;i+=dma) { memset(pcm,0,sizeof pcm); run(dma); }
    pcm[1]=1000000; run(1); assert(machine.position==2);
    ++port[LLFX_RETRIG_SEQ];
    run(1); assert(machine.position==0);
}
static void free_rate(void)
{
    memset(&machine,0,sizeof machine);
    memset(pcm,0,sizeof pcm);
    set(0,2); set(5,0); set(6,0); set(13,0); set(14,16);
    const unsigned rates[]={1,100,109,118,127,145};
    const float periods[]={192000,3000,1500,750,375,93.75f};
    for (unsigned i=0;i<6;++i) {
        set(3,rates[i]); run(1);
        assert(machine.period==periods[i]);
    }
    // A real 512 Hz sequence makes 512 transitions per second at 48 kHz.
    unsigned previous=machine.position, transitions=0;
    for (unsigned i=0;i<48000;++i) {
        run(1);
        if (previous!=machine.position) ++transitions;
        previous=machine.position;
    }
    assert(transitions==512);
}

static void poly_pitch_chord(unsigned interval,unsigned shift)
{
    Voice reference={0};
    uint8_t controls[]={shift,0,100,0,0,0};
    int32_t mono[16];
    memset(&machine,0,sizeof machine);
    set(0,0); set(1,interval); set(6,0); set(8,0);
    set(9,0); set(10,0); set(11,100);
    // Compare the wet signal to POLYPITCH on a sustained E minor chord.
    // Right-only input must be summed once, with the wet voice centered.
    for (unsigned at=0;at<24000;at+=8) {
        for (unsigned j=0;j<8;++j) {
            double t=(at+j)*6.28318530718/48000.;
            int sample=(int)(650000*(cos(164.81*t)+cos(196*t)+cos(246.94*t)));
            sample=(sample/2)*2; // exact half-scale integer reference
            mono[2*j]=mono[2*j+1]=sample/2;
            pcm[2*j]=0; pcm[2*j+1]=sample;
        }
        llfx_process(&machine,port,pcm,8);
        poly_pitch_reference(&reference,controls,mono,8);
        for (unsigned j=0;j<8;++j) {
            assert(pcm[2*j]==pcm[2*j+1]);
            assert(abs(pcm[2*j+1]-mono[2*j+1])<=2);
        }
    }
}

static void pitched_chord(unsigned interval,double ratio)
{
    memset(&machine,0,sizeof machine);
    set(0,0); set(1,interval); set(6,0); set(8,0);
    set(9,0); set(10,0); set(11,100);
    Voice reference={0};
    uint8_t controls[]={ratio<1. ? 12 : 36,0,100,0,0,0};
    int32_t mono[16];
    const double notes[]={192,480,288};
    double re[3]={0}, im[3]={0}, ref_re[3]={0}, ref_im[3]={0};
    for (unsigned at=0;at<7200;at+=8) {
        for (unsigned j=0;j<8;++j) {
            double t=(at+j)*6.28318530718/48000.;
            int l=(int)(250000*(cos(notes[0]*t)+cos(notes[1]*t)));
            int r=(int)(250000*cos(notes[2]*t));
            pcm[2*j]=2*l;
            pcm[2*j+1]=2*r;
            mono[2*j]=mono[2*j+1]=l+r;
        }
        llfx_process(&machine,port,pcm,8);
        poly_pitch_reference(&reference,controls,mono,8);
        for (unsigned j=0;j<8;++j) {
            assert(pcm[2*j]==pcm[2*j+1]);
            assert(abs(pcm[2*j]-mono[2*j])<=2);
            if (at<1200) continue;
            for (unsigned k=0;k<3;++k) {
                double phase=(at+j)*6.28318530718/48000.*notes[k]*ratio;
                re[k]+=pcm[2*j]*cos(phase); im[k]+=pcm[2*j]*sin(phase);
                ref_re[k]+=mono[2*j]*cos(phase); ref_im[k]+=mono[2*j]*sin(phase);
            }
        }
    }
    // With one shared correlation guide, a mixed stereo chord is equivalent
    // to the existing mono POLYPITCH fed the same summed signal. Separate
    // channel amplitude targets would imply retaining two independent heads.
    for (unsigned k=0;k<3;++k) {
        double amplitude=2*hypot(re[k],im[k])/6000;
        double expected=2*hypot(ref_re[k],ref_im[k])/6000;
        printf("POLY mono mix %.0f Hz ratio %.1f amplitude %.1f (reference %.1f)\n",
               notes[k],ratio,amplitude,expected);
        assert(fabs(amplitude-expected)<=2.);
    }
}
static void classic_note(double hz,int semitones)
{
    memset(&machine,0,sizeof machine);
    set(33,1); set(0,0); set(1,24+semitones); set(6,0); set(8,0);
    set(9,0); set(10,0); set(11,100);
    double target=hz*pow(2.,semitones/12.), re=0.,im=0.,energy=0.;
    for (unsigned at=0;at<24000;at+=8) {
        for (unsigned i=0;i<8;i++) {
            double t=(at+i)*6.28318530718/48000.;
            pcm[2*i]=(int)(1800000*(sin(hz*t)+.25*sin(2*hz*t)));
            pcm[2*i+1]=0;
        }
        llfx_process(&machine,port,pcm,8);
        for (unsigned i=0;i<8;i++) {
            assert(abs(pcm[2*i]-pcm[2*i+1])<=1);
            if (at<12000) continue;
            double phase=(at+i)*6.28318530718/48000.*target;
            re+=pcm[2*i]*cos(phase); im+=pcm[2*i]*sin(phase);
            energy+=(double)pcm[2*i]*pcm[2*i];
        }
    }
    assert(fabs(machine.classic.period*hz/48000.-1.)<.05);
    assert(2*(re*re+im*im)>energy*12000*.75);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb"); assert(f);
    size_t n=fread(package,1,sizeof package,f); fclose(f);
    assert(n>68 && n<sizeof package && package[33]==6);
    const int8_t *bank=(const int8_t *)package+n-68-((package[4]&63)==2 ? package[n-6]+256*package[n-5] : 0);
    memcpy(port+LLFX_SNAPSHOT32_PATTERNS,&bank,sizeof bank);
    check(8); check(16); attack_chord(8); attack_chord(16);
    free_rate(); poly_pitch_chord(12,12); poly_pitch_chord(36,36);
    pitched_chord(12,.5); pitched_chord(36,2);
    classic_note(30.87,12); classic_note(82.41,-12); classic_note(440,7);
    puts("PASS CLASSIC bass and guitar, PITSCHMASCHINE 512 Hz, POLYPITCH chord parity, mono wet / stereo dry, sequencer, retrig and bypass");
}
