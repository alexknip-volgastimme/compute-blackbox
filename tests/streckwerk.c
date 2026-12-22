// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../modules/pedal-effects/streckwerk/streckwerk.c"
#include "streckwerk-controls.h"

static Streckwerk state;
static uint8_t port[LLFX_SNAPSHOT32_PORT_BYTES];
static unsigned frame;

static void set(unsigned field, unsigned value)
{
    assert(value <= controls[field].max && value >= controls[field].min);
    uint8_t *p = port + LLFX_SNAPSHOT32_VALUES;
    for (unsigned j = 0; j < controls[field].width; ++j) {
        unsigned bit = controls[field].bit + j;
        unsigned mask = 1u << (bit & 7);
        p[bit / 8] = (p[bit / 8] & ~mask) | ((value >> j & 1u) ? mask : 0);
    }
}

static void factory_reset(void)
{
    memset(&state, 0, sizeof state);
    memset(port, 0, sizeof port);
    frame = 0;
    for (unsigned j = 0; j < CONTROL_COUNT; ++j) set(j, controls[j].initial);
}

// Keep algorithm regressions independent of the current musical factory patch.
static void reset(void)
{
    factory_reset();
    set(F_ENGINE, GRAIN);
    set(F_WINDOW_RAND, 0);
    set(F_XFADE, 35);
    set(F_CAPTURE, 80);
    set(F_STRETCH, 32);
    set(F_STRETCH_RAND, 0);
    set(F_AMP_ATTACK, 20);
    set(F_AMP_RELEASE, 250);
    set(F_GRAIN_SIZE, 40);
    set(F_SIZE_RAND, 0);
    set(F_DETUNE, 0);
    set(F_POLY, 0);
}

static void process(Streckwerk *instance, int32_t *pcm, unsigned frames)
{
    memcpy(port + LLFX_SNAPSHOT32_RAW, &pcm, sizeof pcm);
    memcpy(port + LLFX_AUDIO_FRAME, &frame, sizeof frame);
    llfx_process(instance, port, pcm, frames);
    frame += frames;
}

static void tone(unsigned frames, float hz, int gain)
{
    assert(!(frames & 7));
    for (; frames; frames -= 8) {
        int32_t block[16];
        for (unsigned j = 0; j < 8; ++j)
            block[2*j] = block[2*j+1] = (int)(gain * sinf((frame+j) * hz * (6.28318530718f/RATE)));
        process(&state, block, 8);
    }
}

// Exercise the actual factory snapshot without substituting test controls.
static void factory_patch(void)
{
    factory_reset();
    tone(9600, 110.f, 1800000);
    assert(state.engine == 0 && !state.polyphonic && state.valid && state.active);
    assert(state.capture_frames == 152*MS && state.size[state.latest] == 152*MS);
    assert(state.amp_attack == 20*MS && state.amp_release == 250*MS);
    assert(fabsf(state.loop_fade - .24f) < 1e-6f);
    assert(state.window_random == .5f && !state.detune);
    assert(state.mix == 1.f && state.attack_gain == 1.f && !state.spread);
    assert(!state.retrig_mode && !state.retrig_step && !state.next_trig && !state.foot_enabled);
    Player *p = &state.player[state.primary];
    assert(p->loop_window >= 114*MS && p->loop_window <= 152*MS);
    unsigned window = p->loop_window;
    tone(9600, 110.f, 1800000);
    assert(state.active && p->loop_window == window);
    tone(RATE, 0.f, 0);
    assert(!state.active && !state.tail);
}

static void short_note_release(void)
{
    reset();
    set(F_INITIAL_ATK, 0);
    set(F_CAPTURE, 200);
    set(F_WINDOW_RAND, 100);
    tone(480, 82.4f, 1600000);
    assert(state.capture == WAIT_CAPTURE && !state.count);
    tone(480, 82.4f, 1600000);
    assert(state.capture == RECORDING && state.count <= 240 && state.count > 160);
    tone(240, 82.4f, 1600000);
    tone(4800, 0.f, 0);
    assert(state.valid && state.size[0] >= MIN_CAPTURE && state.size[0] < 9600);
    assert(state.active && state.envelope[0].amp.value > 0.f && state.envelope[0].releasing);

    tone(14000, 0.f, 0);
    assert(!state.active);
}

static void pedal_processing(unsigned engine, unsigned latch)
{
    reset();
    set(F_ENGINE, engine);
    set(F_INITIAL_ATK, 0);
    set(F_CAPTURE, 20);
    set(F_HOLD_MODE, 1);
    set(F_PEDAL_HOLD, 1);
    set(F_FOOT_MODE, latch);
    int32_t stereo[32], block[32];
    for (unsigned i=0; i<32; ++i) stereo[i] = i&1 ? -250000 : 900000;
    for (unsigned i=0; i<200; ++i) {
        memcpy(block, stereo, sizeof block);
        process(&state, block, 16);
        assert(!memcmp(block, stereo, sizeof block));
    }
    assert(state.bypassed && !state.capture && !state.valid && !state.active);
    ++port[LLFX_FOOT_PRESSES];
    port[LLFX_FOOT_HELD] = 1;
    tone(48, 110.f, 1600000);
    if (latch) port[LLFX_FOOT_HELD] = 0;
    tone(3600, 110.f, 1600000);
    assert(!state.bypassed && state.active && state.valid && !state.dry.value);
    memset(block, 0, sizeof block);
    process(&state, block, 16);
    assert(block[0] || block[2]);
    // NEXT TRIG must not keep playing after a release or a second tap.
    if (latch) ++port[LLFX_FOOT_PRESSES];
    port[LLFX_FOOT_HELD] = 0;
    tone(TRANSITION, 0.f, 0);
    assert(state.bypassed && !state.active && !state.valid && !state.tail);
    memcpy(block, stereo, sizeof block);
    process(&state, block, 16);
    assert(!memcmp(block, stereo, sizeof block));

    // Re-enable in silence, then cancel a pending capture.
    ++port[LLFX_FOOT_PRESSES];
    port[LLFX_FOOT_HELD] = 1;
    tone(200, 0.f, 0);
    assert(!state.bypassed && !state.active && !state.capture);
    tone(480, 110.f, 1600000);
    assert(state.capture == (engine ? WAIT_CAPTURE : RECORDING));
    ++port[LLFX_HOLD_CANCEL];
    port[LLFX_FOOT_HELD] = 0;
    tone(48, 110.f, 1600000);
    assert(state.bypassed && !state.capture && !state.active && !state.valid);
    set(F_PEDAL_HOLD, 0);
    tone(3600, 110.f, 1600000);
    assert(state.active && !state.bypassed);
    set(F_PEDAL_HOLD, 1);
    tone(8, 110.f, 1600000);
    assert(state.bypassed && state.wet.left);
    // A very fast press during fade-out must not restore the old loop.
    ++port[LLFX_FOOT_PRESSES];
    port[LLFX_FOOT_HELD] = 1;
    tone(48, 0.f, 0);
    assert(!state.bypassed && !state.active && !state.valid && !state.capture);
    set(F_HOLD_MODE, 0);
    tone(3600, 110.f, 1600000);
    assert(state.active);
    tone(RATE, 0.f, 0);
    assert(!state.bypassed && !state.active);
}

static void playback(void)
{
    reset();
    set(F_CAPTURE, 20);
    set(F_INITIAL_ATK, 0);
    set(F_HOLD_MODE, 1);
    set(F_AMP_ATTACK, 100);
    set(F_DETUNE, 100);
    set(F_RETRIG_RATE, 122);
    set(F_STRETCH, 129);
    int32_t initial[16] = {220000, -120000};
    process(&state, initial, 8);
    for (unsigned j = 0; j < 16; ++j) assert(initial[j] == 0);
    tone(3104 + GRAIN_SETTLE, 110.f, 2100000);
    assert(state.valid && state.player[state.primary].scan == 0.f);
    Envelope *e = &state.envelope[state.latest];
    assert(e->amp.value > .4f && e->amp.value < .5f);
    float first_speed = state.player[state.primary].head[0].speed;
    assert(first_speed > 1.f && first_speed <= 1.059464f);
    tone(4800, 0, 0);
    assert(e->amp.value == 1.f && state.player[state.primary].head[0].speed != first_speed);
    set(F_ENGINE, 0);
    set(F_XFADE, 50);
    tone(400, 0, 0);
    assert(state.player[state.primary].engine == 0 && e->amp.value == 1.f);
    tone(3000, 196.f, 1500000);
    assert(state.latest == 1);
    tone(4000, 0, 0);
    set(F_HOLD_MODE, 0);
    set(F_AMP_RELEASE, 1000);
    e = &state.envelope[state.latest];
    tone(8, 0, 0);
    assert(e->releasing);
    tone(4800, 0, 0);
    assert(e->amp.value > .8f && e->amp.value < .95f);

}

enum { FRAMES = 49856 };
static int32_t source[2*FRAMES], output[2*FRAMES], split[2*FRAMES];
static Streckwerk other;

static void partition(unsigned engine, unsigned max_risk)
{
    reset();
    set(F_ENGINE, engine);
    set(F_HOLD_MODE, 1);
    set(F_INITIAL_ATK, 0);
    set(F_CAPTURE, 20);
    set(F_AMP_ATTACK, 0);
    set(F_CHANGE_FADE, 100);
    set(F_SPREAD, max_risk ? 100 : 0);
    set(F_XFADE, max_risk ? 50 : 0);
    set(F_GRAIN_SIZE, max_risk ? 5 : 200);
    set(F_SIZE_RAND, max_risk ? 100 : 0);
    set(F_STRETCH_RAND, max_risk ? 100 : 0);
    set(F_WINDOW_RAND, max_risk ? 100 : 0);
    set(F_DETUNE, max_risk ? 100 : 0);
    set(F_RETRIG_RATE, max_risk ? 122 : 1);
    float hz = 7.5f;
    memcpy(port+LLFX_SYNC_HZ, &hz, sizeof hz);
    for (unsigned j = 0; j < FRAMES; ++j) {
        unsigned part = j / 10000, at = j % 10000;
        float phase = j * (6.28318530718f / RATE);
        float chord = .65f*sinf(phase*110.f) + .25f*sinf(phase*164.8f) + .1f*sinf(phase*220.f);
        source[2*j] = at < 4500 ? (int)(1200000.f * (part+1) * chord) : 0;
        source[2*j+1] = source[2*j]/2 + 17;
    }
    memcpy(output, source, sizeof source);
    memcpy(split, source, sizeof source);
    memset(&other, 0, sizeof other);
    for (unsigned j = 0; j < FRAMES; j += 8) process(&state, output + 2*j, 8);
    frame = 0;
    for (unsigned j = 0; j < FRAMES; j += 16) process(&other, split + 2*j, 16);
    assert(!memcmp(output, split, sizeof output));
    assert(!memcmp(&state, &other, sizeof state));
    assert(state.active && state.size[0] == 960 && state.size[1] == 960);
    unsigned stereo = 0, audible = 0;
    for (unsigned j = 0; j < FRAMES; ++j) {
        assert(output[2*j] >= -9000000 && output[2*j] <= 9000000);
        assert(output[2*j+1] >= -9000000 && output[2*j+1] <= 9000000);
        stereo |= output[2*j] != output[2*j+1];
        audible |= output[2*j] != 0;
    }
    assert(audible && stereo == max_risk);
    // A second instance can remain quiet even while the first is looping.
    memset(&other, 0, sizeof other);
    int32_t silence[16] = {0};
    process(&other, silence, 8);
    assert(!other.active && state.active);
}

static void stereo_fold(void)
{
    reset();
    set(F_INITIAL_ATK, 0);
    set(F_CAPTURE, 20);
    set(F_AMP_ATTACK, 0);
    set(F_HOLD_MODE, 1);
    memset(&other, 0, sizeof other);
    unsigned spread_seen = 0;
    for (unsigned at = 0; at < 9000; at += 8) {
        int32_t center[16], spread[16];
        for (unsigned j = 0; j < 8; ++j)
            center[2*j] = center[2*j+1] = (int)(1800000.f*sinf((at+j)*.024f));
        memcpy(spread, center, sizeof spread);
        set(F_SPREAD, 0);
        frame = at;
        process(&state, center, 8);
        set(F_SPREAD, 100);
        frame = at;
        process(&other, spread, 8);
        for (unsigned j = 0; j < 16; j += 2) {
            assert(abs(spread[j]+spread[j+1]-2*center[j]) <= 4);
            spread_seen |= spread[j] != spread[j+1];
        }
    }
    assert(spread_seen);
}

// One six-string downstroke, then a second, quieter stroke after a rest.
// Count actual starts of capture rather than changes in the wet waveform.
static void strummed_chords(void)
{
    const float strings[]={82.41f,123.47f,164.81f,207.65f,246.94f,329.63f};
    reset();
    set(F_CAPTURE, 20);
    set(F_HOLD_MODE, 1);
    for (unsigned stroke=0; stroke<2; ++stroke) {
        unsigned captures=0;
        for (unsigned i=0; i<RATE; i+=8) {
            int32_t block[16];
            for (unsigned j=0; j<8; ++j) {
                float chord=0;
                for (unsigned k=0; k<6; ++k)
                    if (i+j>=150*k) chord+=sinf((i+j-150*k)*strings[k]*(6.28318530718f/RATE));
                block[2*j]=block[2*j+1]=(int)(chord*(stroke ? 230000 : 720000)*expf(-(float)(i+j)/100000.f));
            }
            unsigned before=state.capture;
            process(&state,block,8);
            captures+=before==IDLE && state.capture!=IDLE;
        }
        assert(captures==1);
        tone(9600,0,0);
    }
}

static void random_windows_and_grains(void)
{
    reset();
    set(F_CAPTURE, 200);
    set(F_WINDOW_RAND, 100);
    set(F_HOLD_MODE, 1);
    set(F_DETUNE, 100);
    set(F_GRAIN_SIZE, 5);
    tone(10400,110,2100000);
    assert(state.size[state.latest]==CAPACITY);
    Player *p=&state.player[state.primary];
    float previous=p->head[p->newest].speed;
    unsigned grains=0;
    for (unsigned i=0;i<400;++i) {
        unsigned head=p->newest;
        tone(8,0,0);
        float speed=p->head[p->newest].speed;
        assert(speed>=1.f && speed<=1.059464f);
        if (p->newest!=head) {
            assert(speed!=previous && p->head[head].speed==previous);
            ++grains;
        } else assert(speed==previous);
        previous=speed;
    }
    assert(grains>12);
    set(F_RETRIG_RATE,122);
    unsigned bank=state.latest;
    for (unsigned i=0;i<150;++i) {
        tone(8,0,0);
        unsigned current=state.player[state.primary].length;
        assert(state.latest==bank && state.capture==IDLE);
        assert(current==CAPACITY);
    }
    set(F_DETUNE,0);
    tone(2000,0,0);
    p=&state.player[state.primary];
    assert(p->head[p->newest].speed==1.f);
}

// A constant slot signal has no attacks. Trigger only from a separately
// supplied physical right channel, with nonzero padding above its PCM24.
static void raw_trigger_and_slot_capture(unsigned engine)
{
    reset();
    set(F_ENGINE,engine);
    set(F_INITIAL_ATK,0);
    set(F_AMP_ATTACK,0);
    set(F_HOLD_MODE,1);
    set(F_CAPTURE,20);
    const int32_t level=128*2048;
    for (unsigned j=0;j<1500;++j) {
        int32_t input[16], slot[16];
        const int32_t *raw=j<32 ? NULL : input;
        for (unsigned i=0;i<8;++i) {
            input[2*i]=0x55000000;
            input[2*i+1]=0x55000000 | (j>=150 && j<410 ? 0xf00000 : 0);
            // The pick marker ends exactly 720 samples after the detected onset.
            slot[2*i]=slot[2*i+1]=(j>=150 && j<241) ? 2*level : level;
        }
        memcpy(port+LLFX_SNAPSHOT32_RAW,&raw,sizeof raw);
        llfx_process(&state,port,slot,8);
        if (j<=150) assert(!state.valid && !state.capture);
        if (j==151) assert(state.capture==(engine==GRAIN ? WAIT_CAPTURE : RECORDING));
        if (j==240 && engine==GRAIN) assert(!state.count);
        if (j==241 && engine==GRAIN) assert(state.count==8);
        if (j>400 && engine==GRAIN) assert(slot[0]==level && slot[1]==level);
    }
    assert(state.valid && state.size[state.latest]==20*MS && !state.gate);
    for (unsigned i=0;i<20*MS;++i)
        assert(state.pcm[state.latest][i]==(engine!=GRAIN && i<GRAIN_SETTLE ? 256 : 128));
}

static float loop_splice(unsigned control, unsigned cents, unsigned *max_voices)
{
    reset();
    set(F_ENGINE,0);
    set(F_XFADE,control);
    set(F_DETUNE,cents);
    configure(&state,port + LLFX_SNAPSHOT32_VALUES);
    state.random=719;
    enum { length=960 };
    // A ramp gives the worst possible discontinuity at a hard wrap.
    for (int i=0;i<length;++i) state.pcm[0][i]=32*i-15000;
    Player *p=&state.player[0];
    start_player(&state,p,0,0,length);
    unsigned repeats=0;
    float largest=0.f,last=0.f;
    for (unsigned i=0;i<20*length;++i) {
        unsigned newest=p->newest;
        float rate=p->head[newest].speed;
        Output out;
        loop_tick(&state,p,&out);
        Head *head=&p->head[p->newest];
        if (newest!=p->newest) {
            assert(head->speed>=1.f && head->speed<=1.059464f);
            if (cents) assert(head->speed!=rate);
            assert(head->pos==head->speed);
            ++repeats;
        } else assert(head->speed==rate);
        assert(p->voices>=1 && p->voices<=4);
        *max_voices=max_u(*max_voices,p->voices);
        assert(out.mid>=-15001.f && out.mid<=15700.f && out.side==0.f);
        if (i) largest=max_f(largest,fabsf(out.mid-last));
        last=out.mid;
    }
    assert(repeats>=19);
    return largest;
}

// A capture chooses one random window (LOOP) or scan rate (GRAIN).
// Internal repeats/grains must not consume random draws; actual accepted
// RETRIG events must choose new values without writing the capture again.
static void retrig_randomization(unsigned engine)
{
    reset();
    set(F_ENGINE, engine);
    set(F_CAPTURE, 154);
    set(F_GRAIN_SIZE, 40);
    set(F_STRETCH, 32);
    set(F_HOLD_MODE, 1);
    set(F_XFADE, 0);
    set(F_WINDOW_RAND, 100);
    set(F_STRETCH_RAND, 100);
    tone(10400, 110.f, 1600000);
    unsigned bank = state.latest;
    assert(state.valid && state.size[bank] == 154*MS);
    Player *p = &state.player[state.primary];
    unsigned first_window = p->loop_window;
    float first_step = p->scan_step;
    uint32_t seed = state.random;
    for (unsigned i = 0; i < 2400; ++i) {
        tone(8, 0, 0);
        assert(state.latest == bank && state.capture == IDLE && p->length == 154*MS);
        assert(state.random == seed);
        if (engine == GRAIN) {
            assert(p->scan_step == first_step);
            assert(first_step >= 1.f/128.f && first_step <= 1.f);
            // WINDOW RAND must never shorten a grain; SIZE RAND is off.
            assert(p->hop + p->release_frames <= 40*MS);
        } else {
            assert(p->loop_window == first_window);
            assert(first_window >= max_u(MIN_CAPTURE, (p->length+1)/2) && first_window <= p->length);
        }
    }
    set(F_RETRIG_RATE, 122);
    unsigned events = 0, changed = 0;
    unsigned primary = state.primary;
    for (unsigned i = 0; i < 2400; ++i) {
        tone(8, 0, 0);
        assert(state.latest == bank && state.capture == IDLE);
        if (state.primary == primary) continue;
        primary = state.primary;
        p = &state.player[primary];
        ++events;
        if (engine == GRAIN) {
            assert(p->scan_step >= 1.f/128.f && p->scan_step <= 1.f);
            changed += p->scan_step != first_step;
            first_step = p->scan_step;
        } else {
            assert(p->loop_window >= max_u(MIN_CAPTURE, (p->length+1)/2) && p->loop_window <= p->length);
            changed += p->loop_window != first_window;
            first_window = p->loop_window;
        }
    }
    assert(events > 30 && changed > 20);
    if (engine == GRAIN) {
        set(F_STRETCH, 129);
        tone(8, 0, 0);
        assert(state.player[state.primary].scan_step == 0.f);
        set(F_STRETCH_RAND, 0);
        set(F_STRETCH, 32);
        tone(8, 0, 0);
        assert(state.player[state.primary].scan_step == 1.f/32.f);
    }
}

static void logarithmic_ranges(void)
{
    assert(fabsf(logarithmic_draw(32.f, 1.f, 128.f, .5f, 0.f) - 5.656854f) < .002f);
    assert(fabsf(logarithmic_draw(32.f, 1.f, 128.f, .5f, 1.f) - 64.f) < .002f);
    assert(logarithmic_draw(32.f, 1.f, 128.f, 0.f, .1f) == 32.f);
    assert(fabsf(logarithmic_draw(32.f, 1.f, 128.f, 1.f, 0.f) - 1.f) < .002f);
    assert(fabsf(logarithmic_draw(32.f, 1.f, 128.f, 1.f, 1.f) - 128.f) < .002f);
}

// Check the relative floor, depth interpolation and unbiased distribution
// for short, medium and long captures, including an early-ended 5 ms capture.
static void relative_window_ranges(void)
{
    reset();
    state.random = 719;
    const unsigned lengths[] = {5*MS, 7*MS, 20*MS, 80*MS, 152*MS, CAPACITY};
    const float depths[] = {0.f, .25f, .5f, 1.f};
    for (unsigned a = 0; a < sizeof lengths/sizeof lengths[0]; ++a) {
        unsigned length = lengths[a], floor = max_u(MIN_CAPTURE, (length+1)/2);
        for (unsigned b = 0; b < sizeof depths/sizeof depths[0]; ++b) {
            state.window_random = depths[b];
            unsigned range = (unsigned)((length-floor)*depths[b]);
            unsigned minimum = length-range, lo = length, hi = 0;
            unsigned sum = 0;
            for (unsigned j = 0; j < 1024; ++j) {
                unsigned w = window_length(&state, length);
                assert(w >= minimum && w <= length);
                lo = min_u(lo, w);
                hi = max_u(hi, w);
                sum += w;
            }
            if (!range) assert(lo == length && hi == length);
            else {
                assert(lo <= minimum + range/20 + 1);
                assert(hi >= length - range/20 - 1);
                float midpoint = length - .5f*range;
                assert(fabsf(sum/1024.f - midpoint) < .07f*range + 1.f);
            }
        }
    }
}

// Stress four-head overlap across randomized player starts without
// changing the recorded PCM or the selected window inside each player.
static void wide_window_stress(void)
{
    reset();
    state.random=719;

    for (unsigned i=0;i<CAPACITY;++i) state.pcm[0][i]=1200;
    state.loop_fade=.75f;
    state.detune=100.f/1200.f;
    state.window_random=1.f;
    Player *p=&state.player[0];
    start_player(&state,p,0,0,CAPACITY);
    unsigned shortest=CAPACITY, longest=0;
    for (unsigned j=0;j<480000;++j) {
        if (j && j % 9600 == 0) {
            state.window_random = j % 57600 ? 1.f : 0.f;
            start_player(&state, p, 0, 0, CAPACITY);
        }
        unsigned newest=p->newest;
        Output out;
        if (!p->hop && p->release_frames) assert(p->voices<4);
        loop_tick(&state,p,&out);
        assert(p->voices>=1 && p->voices<=4);
        assert(p->hop<CAPACITY && p->release_frames<=CAPACITY);
        assert(fabsf(out.mid-1200.f)<.01f);
        if (p->newest!=newest && state.window_random) {
            unsigned w=p->hop+1+p->release_frames;
            assert(w >= (unsigned)(p->loop_window / 1.059464f) && w <= p->loop_window);
            shortest=min_u(shortest,w);
            longest=max_u(longest,w);
        }
    }
    assert(shortest >= (unsigned)(CAPACITY / 2 / 1.059464f));
    assert(shortest < 125*MS && longest > 170*MS);
}

static int compare_power(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

// Replay one capture for five seconds. A constant note exposes destructive
// interference between heads. A chord has its own beating, so check its
// sustained energy rather than flattening its natural envelope.
static void sustained_grain(unsigned grain_ms, const float *notes, unsigned count)
{
    enum { block = 8, bin = 20 * MS, bins = 250 };
    double power[bins] = {0}, wet_energy = 0, input_energy = 0;
    unsigned onsets = 0;
    reset();
    set(F_CAPTURE, 154);
    set(F_GRAIN_SIZE, grain_ms);
    set(F_STRETCH, 12);
    set(F_DETUNE, 0);
    set(F_INITIAL_ATK, 0);
    set(F_SENS, 48);
    for (unsigned i = 0; i < RATE + bin * bins; i += block) {
        int32_t pcm[2 * block];
        for (unsigned j = 0; j < block; ++j) {
            double sample = 0;
            for (unsigned k = 0; k < count; ++k)
                sample += sin((i+j) * (6.283185307179586 / RATE) * notes[k]);
            sample *= 1000000. / count;
            pcm[2*j] = pcm[2*j+1] = (int32_t)sample;
            if (i >= RATE) input_energy += sample * sample;
        }
        unsigned previous = state.capture;
        process(&state, pcm, block);
        onsets += !previous && state.capture;
        if (i >= RATE) {
            assert(!state.capture && state.envelope[state.latest].amp.value == 1.f);
            for (unsigned j = 0; j < block; ++j) {
                double square = (double)pcm[2*j] * pcm[2*j];
                power[(i-RATE)/bin] += square;
                wet_energy += square;
            }
        }
    }
    assert(onsets == 1 && wet_energy > .85 * input_energy && wet_energy < 1.15 * input_energy);
    if (count == 1) {
        qsort(power, bins, sizeof *power, compare_power);
        assert(power[95*bins/100] < 1.42 * power[5*bins/100]); // under 1.53 dB
    }
}

// Keep the gate open on one bass note. Inside a grain, away from its
// entry crossfade, replay must preserve the curvature of that note. A splice
// from the capture end back to its attack creates extra broadband edges.
static void sustained_grain_body(void)
{
    reset();
    set(F_CAPTURE, 82);
    set(F_STRETCH, 16);
    set(F_GRAIN_SIZE, 40);
    set(F_AMP_ATTACK, 0);
    set(F_AMP_RELEASE, 0);
    set(F_CHANGE_FADE, 0);
    const double amplitude = 2097152., omega = 104. * (6.28318530718 / RATE);
    unsigned bad_blocks = 0, captures = 0, grains = 0;
    for (unsigned i = 0; i < 4 * RATE; i += SLICE) {
        int32_t pcm[2 * SLICE];
        for (unsigned j = 0; j < SLICE; ++j)
            pcm[2*j] = pcm[2*j+1] = (int32_t)(amplitude * sin(omega * (i+j)));
        unsigned before = state.capture;
        Player *p = &state.player[state.primary];
        unsigned body = p->hop >= SLICE && !p->overlap;
        unsigned head = p->newest;
        process(&state, pcm, SLICE);
        captures += !before && state.capture;
        if (i <= RATE) continue;
        assert(state.active && state.gate && !state.capture);
        grains += p->newest != head;
        if (!body) continue;
        for (unsigned j = 2; j < SLICE; ++j) {
            int curvature = pcm[2*j] - 2*pcm[2*j-2] + pcm[2*j-4];
            // PCM16 packing can contribute up to two quantization steps.
            if (abs(curvature) > amplitude * omega * omega + 4098.) {
                ++bad_blocks;
                break;
            }
        }
    }
    printf("82 ms / 16x / 40 ms: %u capture, %u grains, %u blocks with intra-grain edges\n",
           captures, grains, bad_blocks);
    fflush(stdout);
    assert(captures == 1 && grains > 70 && !bad_blocks);
}

// The per-grain draw stays inside the capture, including very short
// recordings. Changing the amount leaves the currently sounding grain alone.
static void grain_size_variation(void)
{
    reset();
    set(F_CAPTURE, 82);
    set(F_GRAIN_SIZE, 40);
    set(F_SIZE_RAND, 100);
    tone(6000, 110.f, 1800000);
    Player *p = &state.player[state.primary];
    assert(state.active && p->length == 82*MS);
    unsigned lo = 82*MS, hi = 5*MS;
    for (unsigned i = 0; i < 256; ++i) {
        p->hop = 0;
        Output out;
        grain_tick(&state, p, &out);
        unsigned size = p->hop + 1 + p->release_frames;
        assert(size >= 5*MS && size <= 82*MS);
        lo = min_u(lo, size);
        hi = max_u(hi, size);
    }
    assert(lo < 8*MS && hi > 72*MS);
    unsigned hop = p->hop;
    set(F_SIZE_RAND, 0);
    tone(8, 110.f, 1800000);
    assert(p->hop == hop-8);
    p->hop = 0;
    Output out;
    grain_tick(&state, p, &out);
    assert(p->hop + 1 + p->release_frames == 40*MS);

    // At either size extreme, every randomized/detuned head fits in its bank.
    set(F_SIZE_RAND, 100);
    set(F_DETUNE, 100);
    for (unsigned length = MIN_CAPTURE; length <= CAPACITY; length *= 2) {
        for (unsigned size = 5; size <= 200; size += 195) {
            set(F_GRAIN_SIZE, size);
            configure(&state, llfx_parameter_data(port));
            start_player(&state, p, 0, GRAIN, length);
            for (unsigned j = 0; j < 32; ++j) {
                unsigned duration = p->hop + p->release_frames;
                Head *h = &p->head[p->newest];
                assert(duration >= min_u(5*MS, (unsigned)(length/h->speed)));
                assert(h->pos >= 0.f && h->pos + (duration-1)*h->speed < length);
                p->scan += p->hop;
                start_grain(&state, p);
            }
        }
    }
}

static void loop_repeats(void)
{
    unsigned voices=0;
    assert(loop_splice(0,100,&voices)>29000.f && voices==1);
    assert(loop_splice(35,0,&voices)<200.f && voices==2);
    assert(loop_splice(63,100,&voices)<150.f && voices==4);

    // Automate the blend while different-speed repeats still own their tails.
    Player *p=&state.player[0];
    for (unsigned j=0;j<20*960;++j) {
        if (j%223==0) state.loop_fade=state.loop_fade==0.f ? .75f : 0.f;
        Output out;
        loop_tick(&state,p,&out);
        assert(p->voices>=1 && p->voices<=4 && fabsf(out.mid)<=15700.f);
    }
}

// Two attacks with independently identifiable constant slot signals. RAW
// stays identical when isolating either captured voice to check their sum.
static void pad_notes(unsigned engine, unsigned hold, unsigned mask, int32_t *mix)
{
    reset();
    set(F_ENGINE,engine);
    set(F_POLY,1);
    set(F_HOLD_MODE,hold);
    set(F_INITIAL_ATK,0);
    set(F_CAPTURE,20);
    set(F_AMP_ATTACK,100);
    set(F_AMP_RELEASE,1000);
    unsigned steals=0;
    for (unsigned i=0;i<24000;i+=8) {
        unsigned note=i/8000, age=i%8000;
        int32_t raw[16], slot[16];
        const int32_t *sidechain=raw;
        memcpy(port+LLFX_SNAPSHOT32_RAW,&sidechain,sizeof sidechain);
        for (unsigned j=0;j<16;++j) {
            raw[j]=age<2000 ? 1800000 : 0;
            slot[j]=(mask & (1u<<note)) ? (note+1)*262144 : 0;
        }
        llfx_process(&state,port,slot,8);
        if (note==1 && age>=1200+(engine==GRAIN ? GRAIN_SETTLE : 0) && age<6000) {
            assert(state.tail && state.latest==1);
            Envelope *old=&state.envelope[0];
            assert(old->releasing && old->amp.value>0.f && old->amp.left);
            if (mask==3) mix[age/8]=slot[0];
            else mix[age/8]-=slot[0];
            if (age==4000 && mask!=3) assert(slot[0]>30000);
        }
        if (state.capture==WAIT_CAPTURE && state.tail) {
            assert(note==2 && !state.count && state.latest==1);
            ++steals;
        }
        if (state.capture==RECORDING) assert(!state.tail);
    }
    assert(steals && state.latest==0 && state.tail);
    // A pedal-enabled foreground voice can change engine and retrigger at 200 Hz.
    // Its separate, older reader must continue its existing release.
    unsigned tail_bank=state.latest^1;
    unsigned remaining=state.envelope[tail_bank].amp.left;
    set(F_PEDAL_HOLD,1);
    set(F_RETRIG_RATE,122);
    set(F_ENGINE,!engine);
    port[LLFX_FOOT_HELD]=1;
    tone(2048,0,0);
    assert(!state.bypassed && state.tail && state.latest==0);
    assert(state.envelope[tail_bank].amp.left==remaining-2048);
    assert(state.player[state.primary].engine!=engine);
    assert(state.player[state.primary^1].engine==engine);
    // The pedal must stop both voices, including the releasing tail.
    Streckwerk both = state;
    port[LLFX_FOOT_HELD]=0;
    tone(TRANSITION,0,0);
    assert(!state.tail && !state.active && state.bypassed);
    // Retire one voice when returning to monophonic operation.
    state = both;
    port[LLFX_FOOT_HELD]=1;
    set(F_POLY,0);
    tone(128,0,0);
    assert(!state.tail);
}

static void polyphonic_sum(void)
{
    for (unsigned engine=0;engine<=1;++engine) {
        for (unsigned hold=0;hold<=1;++hold) {
            int32_t mix[750]={0};
            pad_notes(engine,hold,3,mix);
            pad_notes(engine,hold,1,mix);
            pad_notes(engine,hold,2,mix);
            for (unsigned i=150;i<750;++i) assert(abs(mix[i])<=2);
        }
    }
}

int main(void)
{
    factory_patch();
    grain_size_variation();
    sustained_grain_body();
    polyphonic_sum();
    short_note_release();
    for (unsigned engine=0; engine<2; ++engine)
        for (unsigned latch=0; latch<2; ++latch) pedal_processing(engine, latch);
    playback();
    raw_trigger_and_slot_capture(GRAIN);
    raw_trigger_and_slot_capture(0);
    loop_repeats();
    relative_window_ranges();
    wide_window_stress();
    logarithmic_ranges();
    retrig_randomization(0);
    retrig_randomization(GRAIN);
    const float guitar_chord[] = {82.41f, 123.47f, 164.81f, 207.65f, 246.94f, 329.63f};
    for (unsigned i = 0; i < 2; ++i) {
        unsigned size = i ? 35 : 177;
        sustained_grain(size, (const float[]){220.f}, 1);
        sustained_grain(size, (const float[]){93.5f}, 1);
        sustained_grain(size, guitar_chord, 6);
    }
    strummed_chords();
    random_windows_and_grains();
    stereo_fold();
    for (unsigned engine = 0; engine < 2; ++engine)
        for (unsigned stress = 0; stress < 2; ++stress) partition(engine, stress);
    puts("PASS capture, wet-only, AR, loop overlap, raw sidechain, per-repeat and per-grain detune, 200 Hz, Sync, Hold, banks, stereo, instance isolation");
}
