// SPDX-License-Identifier: GPL-3.0-only
#include "raw.h"
#include "gains.inc"

#if COMPUTE_SCALE_TRACE
#include "../ble/radio.h"
extern int32_t scale_traced(int32_t word, Master *m);
#endif

unsigned master_range=MASTER_RANGE_UNITY;

void master_set(Master *m, unsigned position)
{
    if (position > 100 || m->position == position) return;
    m->position = position;
    m->clipped = 0;
    master_ramp(m, position);
}

// Temporary silence during reconfiguration preserves the logical Master and CLIP.
void master_ramp(Master *m, unsigned position)
{
    // Q40 per squared position, rounded to the existing Q24 ramp target.
    m->target = ((uint64_t)range_factor[master_range]*(position*position) + (1u<<15)) >> 16;
    m->increment = (m->target - m->gain) / RAMP_FRAMES;
    m->remaining = RAMP_FRAMES;
}

int master_db_tenths(unsigned position)
{
    return db_table[position <= 100 ? position : 100] + ((int)master_range-MASTER_RANGE_UNITY)*60;
}

static int32_t scale(int32_t word, Master *m)
{
    const int64_t scaled = (int64_t)pcm24(word) * m->gain;
    if (scaled > (int64_t)8388607 * GAIN_ONE) {
        m->clipped = 1;
        return 8388607;
    }
    if (scaled < (int64_t)-8388608 * GAIN_ONE) {
        m->clipped = 1;
        return -8388608;
    }
    return (int32_t)(scaled / GAIN_ONE);
}

static inline __attribute__((always_inline)) void scale_block(Master *m, const int32_t *rx,
        int32_t *tx, unsigned words, int32_t (*apply)(int32_t, Master *))
{
    for (unsigned i = 0; i < words; i += 2) {
        if (m->remaining) {
            --m->remaining;
            m->gain = m->remaining ? m->gain + m->increment : m->target;
        }
        tx[i] = apply(rx[i], m);
        tx[i + 1] = apply(rx[i + 1], m);
    }
}

// Signed graph samples retain their guard bits through Master attenuation.
void graph_transfer(Master *m, int32_t *pcm, unsigned words)
{
    if (!m->remaining && m->gain == GAIN_ONE) {
        for (unsigned i = 0; i < words; ++i) {
            int32_t sample = pcm[i];
            if ((uint32_t)sample + 8388608u >= 16777216u) {
                pcm[i] = sample < 0 ? -8388608 : 8388607;
                m->clipped = 1;
            }
        }
        return;
    }
#if COMPUTE_PROBE
    extern unsigned probe_reference;
    if (probe_reference&2) {
        for (unsigned i=0;i<words;i+=2) {
            if (m->remaining)
                m->gain=--m->remaining ? m->gain+m->increment : m->target;
            for (unsigned ch=0;ch<2;ch++) {
                int32_t scaled=(int32_t)((int64_t)pcm[i+ch]*m->gain/GAIN_ONE);
                pcm[i+ch]=audio_clip24(scaled);
                if (scaled!=pcm[i+ch]) m->clipped=1;
            }
        }
        return;
    }
#endif
    for (unsigned i = 0; i < words; i += 2) {
        if (m->remaining)
            m->gain = --m->remaining ? m->gain + m->increment : m->target;
        // One ramp step and one gain load per stereo frame. Keep signed
        // division (including truncation towards zero) before saturation.
        int gain=m->gain;
        int32_t left=(int32_t)((int64_t)pcm[i]*gain/GAIN_ONE);
        int32_t right=(int32_t)((int64_t)pcm[i+1]*gain/GAIN_ONE);
        pcm[i]=audio_clip24(left);
        pcm[i+1]=audio_clip24(right);
        if (left!=pcm[i] || right!=pcm[i+1]) m->clipped=1;
    }
}

void raw_transfer(Master *m, const int32_t *rx, int32_t *tx, unsigned words)
{
    if (m->remaining == 0 && m->gain == GAIN_ONE) {
        for (unsigned i = 0; i < words; ++i) tx[i] = pcm24(rx[i]);
        return;
    }
    // Settled attenuation cannot clip a signed PCM24 sample.
    if (!m->remaining && (unsigned)m->gain < GAIN_ONE) {
        int gain = m->gain;
        for (unsigned i = 0; i < words; i += 2) {
            tx[i] = (int32_t)((int64_t)pcm24(rx[i]) * gain / GAIN_ONE);
            tx[i+1] = (int32_t)((int64_t)pcm24(rx[i+1]) * gain / GAIN_ONE);
        }
        return;
    }
#if COMPUTE_SCALE_TRACE
    if (bt_active_cookie == BT_ACTIVE_COOKIE) {
        scale_block(m, rx, tx, words, scale_traced);
        return;
    }
#endif
    scale_block(m, rx, tx, words, scale);
}

static int32_t *silence(int32_t *half, unsigned words)
{
    for (unsigned i = 0; i < words; ++i) half[i] = 0;
    return half;
}

static void discard(DmaPair *p)
{
    if (p->pending[TX]) {
        ++p->stats->missing[RX];
        ++p->stats->underruns;
    }
    if (p->pending[RX]) ++p->stats->missing[TX];
    p->pending[RX] = p->pending[TX] = 0;
}

int32_t *dma_callback(DmaPair *p, Master *m, Direction dir, int32_t *half,
                      int bytes, uint32_t ticks, unsigned banks)
{
    AudioStats *s = p->stats;
    const unsigned words = p->mode->words;
    // ALNK encodes RX in bit 0 and TX in bit 1. Keep the entry snapshot
    // in registers. The caller separately samples ownership after writing.
    _Static_assert(RX == 0 && TX == 1, "ALNK bank bit order");
    const unsigned active = (banks >> dir) & 1u;
    const unsigned free_bank = 1u - active;
    ++s->events[dir];
    if (bytes != (int)p->mode->half_bytes ||
        half != p->base[dir] + free_bank * words) {
#if COMPUTE_BLE
        dma_input_rejected(dir,half,bytes);
#endif
        if (half == p->base[dir] + active * words) ++s->active_reject;
        else ++s->bad_address;
        audio_fault(s,half==p->base[dir]+active*words ? AF_ACTIVE : AF_ADDRESS);
        discard(p);
        return 0;
    }

    unsigned period = p->mode->period_ticks;
    if (p->previous[dir] && ticks - p->at[dir] > period + period / 2) {
        ++s->long_interval[dir];
        audio_fault(s,AF_INTERVAL_RX+dir);
    }
    p->at[dir] = ticks;
    if (p->previous[dir] == half) {
        ++s->repeated[dir];
        audio_fault(s,AF_REPEAT_RX+dir);
        discard(p);
        if (dir == TX) {
            ++s->underruns;
            return silence(half, words);
        }
        return 0;
    }
    p->previous[dir] = half;

    unsigned elapsed = ticks - p->since;
    if (p->pending[dir] || (p->pending[1-dir] && elapsed >= period / 2)) {
        if (elapsed >= period / 2) ++s->expired;
        audio_fault(s,elapsed>=period/2 ? AF_EXPIRED : AF_UNPAIRED);
        discard(p);
    }
    int32_t *partner = p->pending[1-dir];
    if (!partner) {
        p->pending[dir] = half;
        p->since = ticks;
        // A TX-first callback leaves safe output if RX never arrives.
        return dir == TX ? silence(half, words) : 0;
    }

    int32_t *rx = dir == RX ? half : partner;
    int32_t *tx = dir == TX ? half : partner;
    p->pending[RX] = p->pending[TX] = 0;
    if (rx != p->base[RX] + (1u-(banks & 1u)) * words ||
        tx != p->base[TX] + (1u-((banks >> 1) & 1u)) * words) {
        if (rx == p->base[RX] + (banks & 1u) * words ||
            tx == p->base[TX] + ((banks >> 1) & 1u) * words) ++s->active_reject;
        else ++s->bad_address;
#if COMPUTE_BLE
        dma_pair_rejected(rx,tx,words);
#endif
        ++s->underruns;
        audio_fault(s,(rx==p->base[RX]+(banks & 1u)*words || tx==p->base[TX]+((banks >> 1) & 1u)*words) ? AF_ACTIVE : AF_ADDRESS);
        return dir == TX ? silence(tx, words) : 0;
    }
    ++s->first[1-dir];
    if (elapsed > s->max_pair_ticks) s->max_pair_ticks = elapsed;
    unsigned silent = !m->remaining && !m->gain;
#if COMPUTE_BLE
    if (!m3_dma_transfer(m, rx, tx, words)) {
        audio_fault(s,AF_SLICE);
        ++s->underruns;
        return 0;
    }
#elif COMPUTE_M3
    m3_transfer(m, rx, tx, words);
#else
    raw_transfer(m, rx, tx, words);
#endif
    if (silent) p->silent_banks |= 1u << (1u - ((banks >> 1) & 1u));
    ++s->transfers;
    return tx;
}
