// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// LLFX 1.1: process 8 or 16 stereo frames in place before returning. All pointers are CPU0 SRAM. State starts zeroed.
typedef void LlfxProcess(void *state, const uint8_t *parameters,
                         int32_t *stereo, unsigned frames);
// ABI 1.4 synchronous opt-in. The return word is valid only for tagged images.
typedef uint32_t LlfxLatencyProcess(void *state, const uint8_t *parameters,
                                   int32_t *stereo, unsigned frames);
#define LLFX_LATENCY_UNCHANGED UINT32_MAX
#define LLFX_LATENCY_TAG "LLFX-LATENCY-R0\1"
#if LLFX_DYNAMIC_LATENCY
LlfxLatencyProcess llfx_process;
#else
LlfxProcess llfx_process;
#endif

// Graph audio uses codec PCM counts. Three guard bits permit +18.06 dB
// between cooperating modules. The largest two-channel sum still fits int32.
enum { LLFX_FS = 1 << 23, LLFX_BUS_FS = 8 * LLFX_FS };
static inline int32_t llfx_bus_sample(float v)
{
    if (v >= LLFX_BUS_FS) return LLFX_BUS_FS-1;
    if (v <= -LLFX_BUS_FS) return -LLFX_BUS_FS;
    return (int32_t)v;
}

static inline int32_t llfx_audio_sample(float v)
{
#if LLFX_HEADROOM
    return llfx_bus_sample(v);
#else
    if (v >= LLFX_FS-1) return LLFX_FS-1;
    if (v <= -LLFX_FS) return -LLFX_FS;
    return (int32_t)v;
#endif
}

// Inputs have room for the sum. Equal channels retain unity gain.
static inline int32_t llfx_mono(const int32_t *frame)
{
    return (frame[0] + frame[1]) >> 1;
}

// Opt-in ABI 1.4 retain_bypass_state: only this control-only prefix survives a bypass scrub.
// A new instance always starts completely zeroed; the remainder is cleared on re-enable.
enum { LLFX_RETAINED_STATE_BYTES=16 };

// Port profile 2 (module manifest: "host_controls": true).
// The first 16 bytes remain parameter values. A nonzero reset marks a discontinuity.
enum { LLFX_RESET=16, LLFX_BPM=17, LLFX_FOOT_HELD=18, LLFX_FOOT_PRESSES=19,
       LLFX_HOLD_CANCEL=21, LLFX_RETRIG_SEQ=22, LLFX_INPUT_ATTACK=23, LLFX_SYNC_FRAMES=24, LLFX_SYNC_HZ=28,
       LLFX_AUDIO_FRAME=32, LLFX_BEAT_PHASE=36, LLFX_RETRIG_FRAME=40, LLFX_PROCESS_BYTES=44, LLFX_FOOT_UP=0, LLFX_FOOT_DOWN=1,
       LLFX_MIN_BPM=30, LLFX_MAX_BPM=250, LLFX_DEFAULT_BPM=120 };
// Profile 4 extends synchronous packed controls and supplies an immutable
// four-by-sixteen int8_t pattern bank. Native clock offsets stay identical.
enum { LLFX_SEQUENCE_VALUES=LLFX_PROCESS_BYTES, LLFX_SEQUENCE_BYTES=24,
       LLFX_SEQUENCE_PATTERNS=LLFX_SEQUENCE_VALUES+LLFX_SEQUENCE_BYTES };
static inline unsigned llfx_master_bpm(const uint8_t *p) { return p[LLFX_BPM]; }
static inline unsigned llfx_foot_held(const uint8_t *p,unsigned foot)
{ return (p[LLFX_FOOT_HELD]>>foot)&1u; }
static inline uint8_t llfx_foot_presses(const uint8_t *p,unsigned foot)
{ return p[LLFX_FOOT_PRESSES+foot]; }

// Synchronous profile-2 modules declaring input_peak get the pre-graph
// absolute maximum of L/R for each frame. Read only while the request is active.
static inline const int32_t *llfx_input_peak(const uint8_t *p)
{
    const int32_t *peak;
    __builtin_memcpy(&peak,p+24,sizeof peak);
    return peak;
}

// Packed modules declaring raw_input borrow this slice in the CPU0 process or SPL1 head callback.
// The CPU1 tail must not access the pointer. The slice addresses the CPU0 receive
// bank. Each native int32 word carries signed PCM24 in its low 24 bits.
enum {
    LLFX_RAW_INPUT_OFFSET=LLFX_SEQUENCE_PATTERNS+sizeof(const int8_t *),
    LLFX_RAW_INPUT_PORT_BYTES=LLFX_RAW_INPUT_OFFSET+sizeof(const int32_t *),
    LLFX_RAW_INPUT_CHANNELS=2, LLFX_RAW_INPUT_RATE=48000, LLFX_RAW_INPUT_BITS=24
};
// A module declaring snapshot_bytes:32 is compiled with LLFX_SNAPSHOT_BYTES=32.
#ifndef LLFX_SNAPSHOT_BYTES
#define LLFX_SNAPSHOT_BYTES 16
#endif
enum {
    LLFX_SNAPSHOT32_BYTES=32, LLFX_SNAPSHOT32_VALUES=LLFX_PROCESS_BYTES,
    LLFX_SNAPSHOT32_PATTERNS=LLFX_SNAPSHOT32_VALUES+LLFX_SNAPSHOT32_BYTES,
    LLFX_SNAPSHOT32_RAW=LLFX_SNAPSHOT32_PATTERNS+sizeof(const int8_t *),
    LLFX_SNAPSHOT32_PORT_BYTES=LLFX_SNAPSHOT32_RAW+sizeof(const int32_t *)
};
static inline const uint8_t *llfx_parameter_data(const uint8_t *p)
{
    return p+(LLFX_SNAPSHOT_BYTES==32 ? LLFX_SNAPSHOT32_VALUES :
              LLFX_SNAPSHOT_BYTES==24 ? LLFX_SEQUENCE_VALUES : 0);
}

// Opt-in synchronous sequence telemetry. Reserve byte zero of instance state.
static inline void llfx_sequence_playhead(void *state, unsigned one_based)
{
    *(volatile uint8_t *)state=(uint8_t)one_based;
}

static inline const int8_t *llfx_sequence_patterns(const uint8_t *p)
{
    const int8_t *bank;
    __builtin_memcpy(&bank,p+(LLFX_SNAPSHOT_BYTES==32 ? LLFX_SNAPSHOT32_PATTERNS :
                             LLFX_SEQUENCE_PATTERNS),sizeof bank);
    return bank;
}
static inline const int32_t *llfx_raw_input(const uint8_t *p)
{
    const int32_t *pcm;
    __builtin_memcpy(&pcm,p+(LLFX_SNAPSHOT_BYTES==32 ? LLFX_SNAPSHOT32_RAW : LLFX_RAW_INPUT_OFFSET),sizeof pcm);
    return pcm;
}

static inline unsigned llfx_raw_input_frames(const uint8_t *p,unsigned frames)
{
    return llfx_raw_input(p) ? frames : 0;
}

static inline int32_t llfx_raw_input_sample(const int32_t *pcm,unsigned frame,unsigned channel)
{
    uint32_t bits=(uint32_t)pcm[frame*LLFX_RAW_INPUT_CHANNELS+channel] & 0xffffffu;
    return (int32_t)(bits ^ 0x800000u)-0x800000;
}

// ABI 1.4 fields are unsigned absolute values, least-significant bit first.
static inline unsigned llfx_bits(const uint8_t *values, unsigned bit, unsigned width)
{
    unsigned word=values[bit/8], span=bit%8+width;
    if (span>8) word|=(unsigned)values[bit/8+1]<<8;
    if (span>16) word|=(unsigned)values[bit/8+2]<<16;
    return (word>>(bit%8)) & ((1u<<width)-1);
}

// Profile 3. Period and frequency are zero in free mode. Frame counters wrap
// modulo 2^32. Phase counts 0..2879999 within the current quarter note.
static inline uint32_t llfx_clock_word(const uint8_t *p, unsigned offset)
{
    uint32_t word;
    __builtin_memcpy(&word,p+offset,sizeof word);
    return word;
}
static inline float llfx_clock_float(const uint8_t *p, unsigned offset)
{
    float value;
    __builtin_memcpy(&value,p+offset,sizeof value);
    return value;
}
static inline float llfx_sync_hz(const uint8_t *p, float free_hz)
{
    float hz=llfx_clock_float(p,LLFX_SYNC_HZ);
    return hz>0.f ? hz : free_hz;
}
static inline float llfx_sync_frames(const uint8_t *p, float free_frames)
{
    float frames=llfx_clock_float(p,LLFX_SYNC_FRAMES);
    return frames>0.f ? frames : free_frames;
}

static inline float llfx_sync_seconds(const uint8_t *p, float free_seconds)
{
    return llfx_sync_frames(p,free_seconds*48000.f)*(1.f/48000.f);
}

// Custom Sync controls use the native division numbers 1..18. Straight,
// triplet and dotted groups each start at a whole note and halve six times.
static inline unsigned llfx_tempo_bpm(unsigned bpm)
{
    return bpm>=LLFX_MIN_BPM && bpm<=LLFX_MAX_BPM ? bpm : LLFX_DEFAULT_BPM;
}
static inline float llfx_tempo_frames(unsigned bpm, unsigned division)
{
    if (!division || division>18) return 0.f;
    unsigned ticks = division<=6 ? 384u>>(division-1) :
                     division<=12 ? 256u>>(division-7) : 576u>>(division-13);
    return (30000.f/llfx_tempo_bpm(bpm))*ticks;
}
static inline float llfx_tempo_hz(unsigned bpm, unsigned division)
{
    if (!division || division>18) return 0.f;
    float whole = division<=6 ? 96.f/(60.f*384.f) :
                  division<=12 ? 96.f/(60.f*256.f) : 96.f/(60.f*576.f);
    unsigned note = division<=6 ? division-1 : division<=12 ? division-7 : division-13;
    return (whole*(1u<<note))*llfx_tempo_bpm(bpm);
}
static inline float llfx_beat_phase(const uint8_t *p)
{
    return llfx_clock_word(p,LLFX_BEAT_PHASE)*(1.f/2880000.f);
}
static inline unsigned llfx_retrig_offset(const uint8_t *p,unsigned frames)
{
    // Use after detecting a changed sequence. An overdue event fires on
    // sample zero of the next available job (including worker recovery).
    uint32_t delta=llfx_clock_word(p,LLFX_RETRIG_FRAME)-llfx_clock_word(p,LLFX_AUDIO_FRAME);
    return delta<frames ? delta : 0;
}
