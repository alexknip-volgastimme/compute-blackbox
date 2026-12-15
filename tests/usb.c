// SPDX-License-Identifier: GPL-3.0-only
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "raw.h"
#define BOOT_MODE 5
static int active_mode = BOOT_MODE;
static AudioStats stats;
static DmaPair dma = {.mode = &modes[5], .stats = &stats};
#include "../firmware/core/m3_audio.h"
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "../firmware/hardware/bsp/usb.c"

static FILE *clock_log;
static volatile unsigned lcd_pixels;
static void lcd_win(unsigned x, unsigned y, unsigned w, unsigned h)
{ assert(x+w <= 240 && y+h <= 240); }
static void lcd_px(uint16_t c) { lcd_pixels += c != 0; }
static void lcd_end(void) {}
#include "../firmware/hardware/lcd_text.h"

static uint64_t nanoseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static void maximum(uint64_t *max, uint64_t start)
{
    uint64_t delta = nanoseconds()-start;
    if (delta > *max) *max = delta;
}

static unsigned control(unsigned type, unsigned req, unsigned value, unsigned index, unsigned len)
{
    uint8_t setup[] = {type, req, value, value >> 8, index, index >> 8, len, len >> 8};
    memcpy(ep0buf, setup, 8);
    endpoint_regs[0][1] = 1;
    ep0_service();
    return endpoint_regs[0][1];
}
static void frequency(unsigned ep, unsigned rate)
{
    assert(control(0x22, 1, 256, ep, 3) == 0x40);
    ep0buf[0] = rate; ep0buf[1] = rate >> 8; ep0buf[2] = rate >> 16;
    endpoint_regs[0][1] = 1;
    endpoint_regs[0][6] = 3;
    ep0_service();
    assert(endpoint_regs[0][1] == (rate == 44100 || rate == 48000 ? 0x48u : 0x60u));
}
static void check_string(unsigned index, const char *expected)
{
    const uint8_t *descriptor;
    uint16_t length;
    assert(get_desc(0x300 | index, &descriptor, &length));
    assert(length == 2 + 2 * strlen(expected));
    assert(descriptor[0] == length && descriptor[1] == 3);
    for (unsigned i = 0; expected[i]; ++i) {
        assert(descriptor[2 + i * 2] == (uint8_t)expected[i]);
        assert(descriptor[3 + i * 2] == 0);
    }
}

static void describe(void)
{
    const uint8_t *d;
    uint16_t len;
    assert(get_desc(0x100, &d, &len) && len == 18);
    assert(d[4] == 0xef && d[5] == 2 && d[6] == 1);
    assert(d[8] == 0x54 && d[9] == 0x36 && d[10] == 0x56 && d[11] == 0x77);
    check_string(d[14], "Jieli Technology");
    check_string(d[15], "COMPUTE");
    assert(get_desc(0x200,&d,&len));
    assert(len == (d[2] | d[3] << 8) && d[4] == 5);
    unsigned formats = 0, endpoints = 0, groups = 0, collections = 0;
    unsigned interface = 255;
    for (unsigned i = 0; i < len; i += d[i]) {
        assert(d[i] >= 2 && i+d[i] <= len);
        if (d[i+1] == 0x0b) {
            const uint8_t pcm[] = {8, 11, 0, 3, 1, 1, 0, 5};
            const uint8_t midi[] = {8, 11, 3, 2, 1, 1, 0, 9};
            assert(d[i] == sizeof pcm && groups < 2);
            assert(!memcmp(d+i, groups == 0 ? pcm : midi, sizeof pcm));
            check_string(d[i+7], "COMPUTE");
            ++groups;
        }
        if (d[i+1] == 4) {
            interface = d[i+2];
            if (interface == 0 || interface == 3)
                check_string(d[i+8], "COMPUTE");
        }
        if (d[i+1] == 0x24 && d[i+2] == 1 && (interface == 0 || interface == 3)) {
            if (interface == 0) {
                assert(d[i] == 10 && d[i+7] == 2 && d[i+8] == 1 && d[i+9] == 2);
            } else {
                assert(d[i] == 9 && d[i+7] == 1 && d[i+8] == 4);
            }
            collections |= 1u << interface;
        }
        if (d[i] == 14 && d[i+1] == 0x24 && d[i+2] == 2) {
            assert(!memcmp(d+i+7, (uint8_t[]){2,0x44,0xac,0,0x80,0xbb,0},7));
            ++formats;
        }
        if (d[i+1] == 5) {
            unsigned ep = d[i+2];
            if (ep == 0x84) assert(interface == 1 && d[i+3] == 0x0d);
            else if (ep == 4) assert(interface == 2 && d[i+3] == 0x09);
            else assert((ep == 1 || ep == 0x81) && interface == 4 && d[i+3] == 2);
            ++endpoints;
        }
    }
    assert(groups == 2 && collections == ((1u << 0) | (1u << 3)));
    assert(formats == 2 && endpoints == 4);
}
static void configure(unsigned rate)
{
    common_regs[S_INTRUSB] = 4;
    usb_poll();
    assert(usb.config == 0 && !usb_audio.capture.enabled && !usb_audio.playback.enabled);
    assert(control(0,9,1,0,0) == 0x48);
    frequency(0x84,32000);
    frequency(0x84,rate);
    assert(usb_audio.playback.rate == 44100);
    frequency(4,rate);
    for (int out = 0; out <= 1; ++out) {
        assert(control(0xa2,0x81,256,out ? 4 : 0x84,3) == 0x0a);
        assert(ep0_bytes == 3 && (ep0buf[0] | (unsigned)ep0buf[1] << 8) == rate);
    }
    active_mode = BASELINE;
    assert(control(1,11,1,UAC_AS_IF,0) == 0x60);
    active_mode = BOOT_MODE;
    assert(control(1,11,1,UAC_AS_IF,0) == 0x48);
    assert(control(1,11,1,UAC_ASO_IF,0) == 0x48);
    usb_poll();
}

static void waveform(void)
{
    UsbStream s = {0};
    usb_stream_set(&s, 44100, 1);
    uint32_t source[USB_PRIME], dest[49];
    const double omega = 6.28318530718 * 997 / 48000;
    for (unsigned i = 0; i < USB_PRIME; ++i) {
        int16_t v = (int16_t)(15000 * sin(i * omega));
        source[i] = (uint16_t)v | (uint32_t)(uint16_t)-v << 16;
    }
    usb_push(&s,source,USB_PRIME);
    double ratio = 48000.0 / 44100;
    usb_convert(&s,dest,49,(float)ratio);
    for (unsigned i = 0; i < 49; ++i) {
        double expected = 15000 * sin((5 + i*ratio) * omega);
        assert(fabs((int16_t)dest[i] - expected) < 75);
        assert(fabs((int16_t)(dest[i] >> 16) + expected) < 75);
    }
}

static void trial(unsigned rate, int drift_ppm, unsigned ms)
{
    configure(rate);
    gate = (SmartGate){.enabled = 1, .gain = 1};
    tuning = 1;
    Master master = {.gain = GAIN_ONE};
    unsigned capture_und = usb_audio.capture.underruns, play_und = usb_audio.playback.underruns;
    unsigned capture_over = usb_audio.capture.overruns, play_over = usb_audio.playback.overruns;
    uint32_t midi_before = mi_w, logged = usb_audio.clock.observations;
    int32_t raw[32], output[32];
    uint64_t clock_phase = 0, capture_frames = 0, max_audio = 0, max_usb = 0, max_tuner = 0;
    const uint32_t host_sample = 0x2100f100u;
    for (unsigned t = 0; t < ms; ++t) {
        // Exercise audible routing and silent tuning under simultaneous duplex,
        // MIDI and LCD traffic at each host rate.
        tuning = (t / 500) % 2 == 0;
        common_regs[S_FRAME1] = t & 255;
        common_regs[S_FRAME2] = (t >> 8) & 7;
        unsigned n = rate/1000 + (rate == 44100 && t % 10 == 9);
        for (unsigned i = 0; i < n; ++i) ep4rx[i] = host_sample;
        endpoint_regs[4][S_RXCSR1-16] = 1;
        endpoint_regs[4][6] = 4*n;
        endpoint_regs[4][1] = 0;
        if (t % 20 == 0) {
            memcpy(ep1rx,(uint8_t[]){11,0xb0,16,t & 127},4);
            endpoint_regs[1][S_RXCSR1-16] = 1; endpoint_regs[1][6] = 4;
            common_regs[S_INTRRX1] = 2;
        }
        uint64_t begin = nanoseconds();
        usb_poll();
        maximum(&max_usb,begin);
        capture_frames += in_bytes/4;
        mi_r = mi_w;
        if (t % 100 == 0) lcd_text(8,196,"Attack AUTO",0xffff,0,1);
        clock_phase += (uint64_t)48000 * (1000000+drift_ppm);
        while (clock_phase >= 16000000000ull) {
            clock_phase -= 16000000000ull;
            ++stats.events[RX];
            for (unsigned i = 0; i < 32; ++i) raw[i] = (i&1) ? -786432 : 786432;
            begin = nanoseconds();
            m3_transfer(&master,raw,output,32);
            maximum(&max_audio,begin);
            if (t % 500 > 20) {
                assert(ep4tx[0] == 0xf4000c00u); // DI capture precedes tuner mute.
                int32_t audible = reamp ? (int16_t)host_sample*256 : raw[0];
                assert(output[0] == (tuning ? 0 : audible));
            }
            // Real foreground pitch work runs between simulated interrupts.
            for (unsigned j = 0; j < 2; ++j) {
                begin = nanoseconds();
                tuner_service(&tuner);
                maximum(&max_tuner,begin);
            }
        }
        usb_poll(); // second TIMER5 poll of this SOF
        if (clock_log && usb_audio.clock.observations != logged) {
            logged = usb_audio.clock.observations;
            fprintf(clock_log,"%u,%d,%u,%u,%u,%u,%.3f,%u,%u,%u,%u,%u,%u,%u,%u\n",
                rate,drift_ppm,t,t & 2047,usb_audio.clock.observed_ms,usb_audio.clock.observed_frames,
                usb_audio.clock.core_hz,usb_audio.capture.write-usb_audio.capture.read,
                usb_audio.playback.write-usb_audio.playback.read,usb_audio.capture.step,
                usb_audio.playback.step,usb_audio.capture.underruns-capture_und,
                usb_audio.playback.underruns-play_und,usb_audio.capture.overruns-capture_over,
                usb_audio.playback.overruns-play_over);
        }
    }
    assert(capture_frames == (uint64_t)rate * ms / 1000);
    fprintf(stderr, "MIDI received=%u packets=%u expected=%u lcd_pixels=%u\n", mi_w-midi_before,usb.rx_pkts,(ms+19)/20,lcd_pixels);
    assert(mi_w-midi_before == (ms+19)/20 && lcd_pixels);
    assert(usb_audio.capture.underruns == capture_und && usb_audio.playback.underruns == play_und);
    assert(usb_audio.capture.overruns == capture_over && usb_audio.playback.overruns == play_over);
    float expected_hz = 48000.f * (1.f + drift_ppm / 1000000.f);
    float error = usb_audio.clock.core_hz - expected_hz;
    assert(usb_audio.clock.observations && error > -10.f && error < 10.f);
    assert(!usb_audio.clock.rejected);
    assert(!usb_missed_in && !usb_bad_packets);
    printf("%u,%d,%u,%llu,%.3f,%u,%u,%u,%u,%llu,%llu,%llu\n",rate,drift_ppm,ms,
        (unsigned long long)capture_frames,usb_audio.clock.core_hz,usb_audio.clock.observed_ms,
        usb_audio.clock.observed_frames,usb_audio.capture.step,usb_audio.playback.step,
        (unsigned long long)max_audio,(unsigned long long)max_usb,(unsigned long long)max_tuner);
    tuning = 0;
    // Miss capture production; prime with fresh DI on the next window.
    for (unsigned i = 0; i < 10; ++i) {
        endpoint_regs[4][1] = 0;
        uac_service();
    }
    assert(usb_audio.capture.underruns == capture_und+1 && ep4tx[0] == 0);
    for (unsigned i = 0; i < 12; ++i) m3_transfer(&master,raw,output,32);
    endpoint_regs[4][1] = 0;
    uac_service();
    assert(usb_audio.capture.primed && ep4tx[0] == 0xf4000c00u);
    // Starve the return, verify zero fill, then fresh priming and recovery.
    reamp = 1;
    for (int i = 0; i < 64; ++i) m3_transfer(&master,raw,output,32);
    assert(output[0] == 0 && usb_audio.playback.underruns == play_und+1);
    for (int i = 0; i < 4; ++i) usb_push(&usb_audio.playback,ep4rx,40);
    m3_transfer(&master,raw,output,32);
    assert(output[0] == (int16_t)host_sample*256);
    for (int i = 0; i < 40; ++i) uac_service();
    assert(!usb_audio.capture.enabled && usb_capture_stalls);
    common_regs[S_INTRUSB] = 1; usb_poll();
    assert(!usb_audio.capture.enabled && !usb_audio.playback.enabled);
    common_regs[S_INTRUSB] = 2; usb_poll();
    assert(usb_audio.playback.enabled && !usb_audio.playback.primed);
    // Host stops advancing FRAME without a suspend interrupt.
    for (unsigned i = 0; i < 240; ++i) usb_poll();
    assert(usb.suspended && !usb_audio.capture.enabled && !usb_audio.playback.enabled);
    common_regs[S_FRAME1] ^= 1;
    for (unsigned i = 0; i < 20; ++i) usb_poll();
    assert(!usb.suspended && usb_audio.playback.enabled && !usb_audio.playback.primed);
    assert(control(1,11,0,UAC_ASO_IF,0) == 0x48);
    assert(control(1,11,0,UAC_AS_IF,0) == 0x48);
}
int main(int argc, char **argv)
{
    unsigned ms = argc > 1 ? (unsigned)strtoul(argv[1],0,10) : 5000;
    if (argc > 2) {
        clock_log = fopen(argv[2],"w");
        assert(clock_log);
        fputs("host_hz,core_ppm,ms,sof,window_ms,window_frames,estimated_core_hz,capture_fill,play_fill,capture_q16,play_q16,capture_und,play_und,capture_over,play_over\n",clock_log);
    }
    waveform();
    usb_start();
    describe();
    puts("host_hz,core_ppm,sim_ms,capture_frames,measured_core_hz,window_ms,window_frames,capture_step_q16,play_step_q16,host_audio_max_ns,host_poll_max_ns,host_tuner_lag_max_ns");
    trial(44100,750,ms);
    trial(48000,-650,ms);
    if (clock_log) assert(fclose(clock_log) == 0);
}
