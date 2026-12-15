// SPDX-License-Identifier: GPL-3.0-only
// AC79 SDK jl_fft.c, fftvec_math_drv.h, WL82.h, eq.h and src.h.
// Completion IRQs are disabled. The caller owns all buffers until completion.
#pragma once
#define HD_REGS(address) ((volatile uint32_t *)(address))
#define HD_FFT HD_REGS(0x1ee0400u)
#define HD_EQ HD_REGS(0x1e000u)
#define HD_EQ_RAM HD_REGS(0x1e800u)
#define HD_SRC HD_REGS(0x14300u)
#define HD_ADDR(p) ((uint32_t)(uintptr_t)(p))

enum { HD_FFT_UNIT, HD_EQ_UNIT, HD_SRC_UNIT, HD_UNITS };
enum { HD_REAL_FFT2048_FORWARD = 0x38000a42 };
typedef struct {
    uint32_t start, register_value, ticks;
    unsigned unit;
} HdJob;

static const uint32_t hd_fft_config[7][2][2] = {
    {{0x20200510,0x40200514}, {0,0}},
    {{0x20400620,0x30400604}, {0x30400512,0x30400506}},
    {{0x20800720,0x40800714}, {0x30800622,0x40800606}},
    {{0x21000830,0x31000804}, {0x31000732,0x31000706}},
    {{0x22000930,0x42000914}, {0x32000832,0x42000806}},
    {{0x24000a40,0x34000a04}, {0x34000942,0x34000906}},
    {{0x28000b40,0x48000b14}, {HD_REAL_FFT2048_FORWARD,0x48000a06}}
};

static volatile uint32_t *hd_con(unsigned unit)
{
    if (unit == HD_FFT_UNIT) return HD_FFT;
    if (unit == HD_EQ_UNIT) return HD_EQ;
    return HD_SRC;
}

// TIMER4 timestamps the doorbell and the first observation of completion.
static HdJob hd_start(unsigned unit, uint32_t con)
{
    dma_sync();
    HdJob job = {.start=fm1_ticks(), .unit=unit};
    *hd_con(unit) = con;
    return job;
}

static HdJob hd_fft_launch(uint32_t *descriptor, int vector, uint32_t constant)
{
    HD_FFT[0] = 0;
    HD_FFT[1] = HD_ADDR(descriptor);
    HD_FFT[2] = constant;
    return hd_start(HD_FFT_UNIT, (1u<<8) | (1u<<6) | ((unsigned)vector<<3) | 1u);
}

static inline HdJob hd_real_fft(uint32_t *descriptor,int32_t *buffer,unsigned config)
{
    descriptor[0]=config|1u;
    descriptor[1]=descriptor[2]=HD_ADDR(buffer);
    descriptor[3]=0;
    return hd_fft_launch(descriptor,0,0);
}

static HdJob hd_eq_launch(const void *in, void *out, void *spill, unsigned frames,
                         unsigned channels, unsigned sections, unsigned format)
{
    unsigned width = format ? 4 : 2;
    unsigned step = width * channels;
    unsigned channel_step = width * 0x10001u;
    HD_EQ[0] = 0;
    HD_EQ[1] = channel_step;
    HD_EQ[2] = channel_step * (channels-1);
    HD_EQ[3] = step * 0x10001u;
    HD_EQ[4] = HD_ADDR(in);
    HD_EQ[5] = HD_ADDR(out);
    HD_EQ[6] = frames-1;
    // At most six documented internal slots. Keep a safe spill address.
    HD_EQ[7] = HD_ADDR(spill);
    return hd_start(HD_EQ_UNIT, (1u<<30) | ((sections-1)<<16) |
                    ((channels-1)<<8) | (format<<6) | (format<<4) | 3u);
}

static HdJob hd_src_launch(const int16_t *in, int16_t *out, int16_t *history,
                          unsigned frames, unsigned room, unsigned in_hz,
                          unsigned out_hz, uint32_t state)
{
    HD_SRC[0] = 0;
    HD_SRC[1] = (out_hz<<16) | in_hz;
    HD_SRC[2] = HD_SRC[3] = 0x10002u; // interleaved stereo, strides in samples
    HD_SRC[4] = HD_ADDR(in);
    HD_SRC[5] = frames;
    HD_SRC[6] = HD_ADDR(out);
    HD_SRC[7] = room;
    HD_SRC[8] = HD_ADDR(history);
    return hd_start(HD_SRC_UNIT, state | (1u<<6) | (1u<<3) | 1u);
}

enum { HD_WAIT, HD_DONE, HD_TIMEOUT };

// One poll is safe to interleave with a CPU reference or other accelerator.
static inline unsigned hd_poll_until(HdJob *job,unsigned timeout)
{
    static const uint32_t done[] = {1u<<7, 1u<<31, 1u<<7};
    static const uint32_t ack[] = {1u<<6, 1u<<30, 1u<<6};
    volatile uint32_t *con = hd_con(job->unit);
    uint32_t value = *con;
    job->ticks = fm1_ticks()-job->start;
    if (value & done[job->unit]) {
        job->register_value = value;
        *con = ack[job->unit];
        dma_sync();
        return HD_DONE;
    }
    if (job->ticks >= timeout) {
        *con = 0;
        dma_sync();
        return HD_TIMEOUT;
    }
    return HD_WAIT;
}

static unsigned hd_poll(HdJob *job)
{
    return hd_poll_until(job,8000u*FM1_TICKS_PER_US);
}
