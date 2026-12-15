// SPDX-License-Identifier: GPL-3.0-only
#define _POSIX_C_SOURCE 200809L
#include "tuner.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#ifdef TUNE_BASELINE
static int tuner_ready(const Tuner *t) { return t->count == TUNE_WINDOW; }
enum { TUNE_BASS_WINDOW = TUNE_WINDOW };
#endif

typedef struct {
    double hz, fundamental, second, third, decay, noise;
} Signal;
typedef struct { unsigned samples, calls; } Result;
static uint64_t peak_ns;
static uint32_t rng=12345;

static uint64_t clock_ns(void)
{
    struct timespec time;
    assert(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time)==0);
    return 1000000000ull*time.tv_sec+time.tv_nsec;
}

static Result detect_phase(Tuner *t, Signal s, unsigned frames,double initial_phase)
{
    Result result={0};
    for (unsigned i=0; i<TUNE_BASS_WINDOW*4; i+=frames) {
        int32_t block[32]={0};
        for (unsigned j=0; j<frames; ++j) {
            double at=(i+j)/48000., phase=6.28318530718*s.hz*at+initial_phase;
            rng=1664525u*rng+1013904223u;
            double noise=2.*(rng>>8)/16777216.-1.;
            double voice=s.fundamental*sin(phase)+s.second*sin(2*phase+.3)+s.third*sin(3*phase-1.1);
            block[2*j+1]=(int32_t)(500000*(exp(-s.decay*at)*voice+s.noise*noise));
        }
        tuner_tap(t,block,frames);
        while (tuner_ready(t)) {
            ++result.calls;
            uint64_t start=clock_ns();
            int done=tuner_service(t);
            uint64_t elapsed=clock_ns()-start;
            if (elapsed>peak_ns) peak_ns=elapsed;
            if (done) {
                result.samples=(i+frames)/4;
                return result;
            }
        }
    }
    assert(!"analysis did not finish");
    return result;
}

static Result detect(Tuner *t,Signal s,unsigned frames)
{
    return detect_phase(t,s,frames,.7);
}

static double note_error(const Tuner *t,double hz)
{
    double ref=(TUNE_A4_DEFAULT+t->reference_offset)*exp2((t->note-69+t->cents/100.)/12);
    return 1200*log2(ref/hz);
}
static void expect(Tuner *t,double hz,double cents)
{
    if (t->note<0 || fabs(note_error(t,hz))>cents+1e-6) {
        fprintf(stderr,"%.3f Hz: note %d %+d cents (error %.2f)\n",hz,t->note,t->cents,note_error(t,hz));
        abort();
    }
}

#ifndef TUNE_BASELINE
static void track_notes(void)
{
    const double notes[]={329.627557,246.941651,30.86771,440,82.406889};
    Tuner tuner={.note=-1};
    double phase=0.;
    const unsigned duration=12000;
    for (unsigned note=0; note<sizeof notes/sizeof *notes; ++note) {
        double hz=notes[note];
        unsigned acquired=0, settled=0;
        for (unsigned i=0; i<duration; i+=8) {
            int32_t block[16]={0};
            for (unsigned j=0; j<8; ++j) {
                unsigned pos=i+j;
                phase+=6.28318530718*hz/48000.;
                rng=1664525u*rng+1013904223u;
                double noise=2.*(rng>>8)/16777216.-1.;
                double voice=.12*sin(phase)+sin(2*phase+.3)+.06*sin(3*phase-1.1);
                block[2*j]=(int32_t)(500000*(exp(-.15*pos/48000.)*voice +
                                    (pos<96 ? .8 : .01)*noise));
            }
            tuner_tap(&tuner,block,8);
            while (tuner_ready(&tuner)) {
                if (!tuner_service(&tuner)) continue;
                if (!acquired && tuner.note>=0 && fabs(note_error(&tuner,hz))<=5.) acquired=i+8;
                if (i>=8400) { expect(&tuner,hz,3); ++settled; }
            }
        }
        assert(acquired && acquired<=8400 && settled);
        printf("Stream %.2f Hz, first valid %.2f ms after note change\n",hz,acquired/48.);
    }
}

static void track_bend(void)
{
    Tuner tuner={.note=-1};
    double phase=0., low=0., high=0.;
    unsigned readings=0;
    for (unsigned i=0;i<38400;i+=16) {
        int32_t block[32]={0};
        for (unsigned j=0;j<16;++j) {
            double sec=(i+j)/48000.;
            double cents=sec<.4 ? 250.*sec : 100.+20.*sin(31.415926536*(sec-.4));
            phase+=6.28318530718*220.*exp2(cents/1200.)/48000.;
            block[2*j]=(int32_t)(500000*(sin(phase)+.35*sin(2*phase)));
        }
        tuner_tap(&tuner,block,16);
        while (tuner_ready(&tuner)) {
            if (!tuner_service(&tuner)) continue;
            assert(tuner.note==57 || tuner.note==58);
            double cents=tuner.cents+100*(tuner.note-57);
            if (i<19200) assert(cents>=0 && cents<=i/192.+2.);
            else if (i>23520) {
                if (!readings || cents<low) low=cents;
                if (!readings || cents>high) high=cents;
                ++readings;
            }
        }
    }
    assert(readings>=5 && low>=76. && low<=91. && high>=109. && high<=124.);
}
#endif

int main(void)
{
    Tuner tuner={.note=-1};
#ifndef TUNE_BASELINE
    for (int ref=TUNE_A4_MIN;ref<=TUNE_A4_MAX;++ref) {
        tuner.reference_offset=ref-TUNE_A4_DEFAULT;
        for (int note=28;note<=88;++note)
            for (int cents=-30;cents<=30;cents+=30) {
                double hz=ref*exp2((note-69+cents/100.)/12);
                detect(&tuner,(Signal){hz,1,.6,0,0,0},16);
                expect(&tuner,hz,3);
            }
    }
    tuner.reference_offset=0;
#endif
    peak_ns=0;
    const double pitch[]={82.406889,110,146.832384,195.997718,246.941651,329.627557,440};
    for (unsigned i=0;i<sizeof pitch/sizeof *pitch;++i) {
        Result r=detect(&tuner,(Signal){pitch[i],1,.6,0,0,0},16);
        expect(&tuner,pitch[i],3);
#ifdef TUNE_BASELINE
        assert(r.samples==TUNE_WINDOW);
#else
        assert(r.samples<TUNE_WINDOW);
#endif
        printf("%.2f Hz: %u samples, %u foreground calls\n",pitch[i],r.samples,r.calls);
    }
    printf("guitar max host slice %llu ns, Tuner %zu bytes\n",(unsigned long long)peak_ns,sizeof tuner);
    peak_ns=0;
    Result low=detect(&tuner,(Signal){20,1,0,0,0,0},8);
    printf("20 Hz: %u samples, %u foreground calls, note %d\n",low.samples,low.calls,tuner.note);
#ifndef TUNE_BASELINE
    assert(low.samples<=TUNE_BASS_WINDOW);
    expect(&tuner,20,3);
    const double bass[]={20,23.12465,27.5,30.86771,41.20344,55,73.41619,97.99886,130.81278};
    for (unsigned i=0;i<sizeof bass/sizeof *bass;++i) {
        double hz=bass[i];
        detect(&tuner,(Signal){hz,1,0,0,0,0},8);
        expect(&tuner,hz,3);
        detect(&tuner,(Signal){hz,.12,1,.06,.15,.01},16);
        expect(&tuner,hz,3);
        detect(&tuner,(Signal){hz,.12,.06,1,.15,.01},8);
        expect(&tuner,hz,3);
    }
    for (double hz=20;hz<1500;hz*=1.027) {
        detect(&tuner,(Signal){hz,1,0,0,0,0},8);
        expect(&tuner,hz,3);
    }
    detect(&tuner,(Signal){1500,1,0,0,0,0},16);
    expect(&tuner,1500,3);
    detect(&tuner,(Signal){30.86771,1,.4,.15,4,.02},8);
    expect(&tuner,30.86771,5);
    detect(&tuner,(Signal){329.627557,1,.4,0,4,.02},16);
    expect(&tuner,329.627557,5);
    detect(&tuner,(Signal){23.12465,1,0,0,2,.03},8);
    expect(&tuner,23.12465,5);
    const double top_strings[]={246.941651,329.627557,349.228231,415.304698,440,523.25113};
    for (unsigned i=0;i<sizeof top_strings/sizeof *top_strings;++i)
        for (unsigned frames=8;frames<=16;frames+=8) {
            double hz=top_strings[i];
            detect(&tuner,(Signal){hz,.12,1,.06,.15,.01},frames);
            expect(&tuner,hz,3);
            detect(&tuner,(Signal){hz,.12,.06,1,.15,.01},frames);
            expect(&tuner,hz,3);
        }
    const double high_notes[]={949.65,1142.11,1255.63,1394.28,1498,1499,1500};
    for (unsigned i=0;i<sizeof high_notes/sizeof *high_notes;++i) {
        double hz=high_notes[i];
        detect(&tuner,(Signal){hz,1,.6,0,0,0},16);
        expect(&tuner,hz,3);
    }
    for (unsigned phase=0;phase<12;++phase) {
        double angle=phase*6.28318530718/12.;
        detect_phase(&tuner,(Signal){1244.507935,1,.8,.6,0,0},16,angle);
        expect(&tuner,1244.507935,3);
        detect_phase(&tuner,(Signal){1125,1,.8,.6,0,0},16,angle);
        expect(&tuner,1125,3);
    }
    detect(&tuner,(Signal){1396.913,.12,1,.06,.15,.01},16);
    expect(&tuner,1396.913,3);
    detect(&tuner,(Signal){110,.008,.001,0,0,.001},8);
    expect(&tuner,110,5);
    track_notes();
    track_bend();
    detect(&tuner,(Signal){.noise=.8},16);
    assert(tuner.note==-1);
#endif
    detect(&tuner,(Signal){0},16);
    assert(tuner.note==-1);
    printf("bass and rest max host slice %llu ns\n",(unsigned long long)peak_ns);
    puts("PASS chromatic tuner, A4 calibration, harmonics and input transitions");
}
