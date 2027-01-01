// SPDX-License-Identifier: GPL-3.0-only
#include "gate.h"
#include "tuner.h"
#include "asrc.h"

#if COMPUTE_M4
#include "effect_route.h"
static EffectRoute guitar_route;
enum { LOAD_EFFECTS = 32 };
#else
enum { LOAD_EFFECTS = 0 };
#endif

#if COMPUTE_M7
#include "llfx.h"
#include "master_eq.h"
#include "aux_audio.h"
static LlfxAuxAudio aux_slice;
static int32_t aux_pcm[2][2*EFFECT_FRAMES];
static unsigned fx_aux_routes(void);
// Foreground requests listening and an optional fade. The callback owns attenuation and
// timestamps onsets before any in-place gate or LLFX processing.
static struct {
    volatile unsigned mode, pending;
    uint32_t start_frame;
    volatile uint32_t onset_frame;
    unsigned attenuation;
} auto_tap __attribute__((section(".noinit")));

enum { AUTO_LISTEN=1, AUTO_RAMP=2, AUTO_FADE=512 }; // 10.7 ms at 48 kHz
static __attribute__((noinline)) void auto_tap_fade(const int32_t *src,int32_t *dst,unsigned frames)
{
    unsigned target=(auto_tap.mode & AUTO_LISTEN) ? AUTO_FADE : 0;
    unsigned attenuation=auto_tap.attenuation;
    for (unsigned i=0;i<frames;++i) {
        attenuation+=(attenuation<target)-(attenuation>target);
        int gain=AUTO_FADE-attenuation;
        for (unsigned ch=0;ch<2;++ch) {
            int v=pcm24(src[2*i+ch]);
            // Split PCM24 before multiplying to keep the product in 32 bits.
            dst[2*i+ch]=(v>>9)*gain+((v&511)*gain>>9);
        }
    }
    auto_tap.attenuation=attenuation;
    if (!attenuation && !target) auto_tap.mode=0;
}
// Scoped to the CPU0 route invocation in this IRQ.
// The validated RX half stays disjoint from all Gate and LLFX output buffers.
static const int32_t *raw_input_slice;
static int32_t tuner_output_last[2];
static uint8_t input_onset;
static void fx_input_attack(const int32_t *raw,unsigned frames,unsigned listeners);
// Nonzero only during a muted admission trial. NULL selects the checked
// input bank, slice_silence primes NAM, other pointers hold the stimulus.
static volatile unsigned admission_frame;
enum { PROBE_SIGNAL_FRAMES=256 };
static const int32_t *admission_signal;
enum { CLOCK_BEAT = 60 * 48000 };
static unsigned master_bpm=LLFX_DEFAULT_BPM;
static volatile uint32_t clock_frame, clock_phase;
#endif
static SmartGate gate;
static GateLearn gate_learn;
static volatile unsigned gate_listening;
static unsigned tuning, reamp, send_gated;
#if COMPUTE_M7
enum { SEND_RAW, SEND_GATE, SEND_OUTPUT };
enum { RETURN_OFF, RETURN_INPUT, RETURN_OUTPUT };
static uint8_t usb_return;
#endif
static Tuner tuner;
static UsbAudio usb_audio;
// Audio callback owns the fade. Its 0..128 level fits signed 24-bit PCM
// multiplication in int32_t and reaches both endpoints exactly.
static int tuner_level = RAMP_FRAMES;
static int32_t tuner_scale(int32_t sample, int level)
{
    return pcm24(sample) * level / RAMP_FRAMES;
}

enum { LOAD_GATE = 1, LOAD_TUNER = 2, LOAD_IN = 4, LOAD_OUT = 8, LOAD_REAMP = 16 };
enum { LOAD_INPUT_MIX=64, LOAD_OUTPUT_MIX=128, LOAD_SEND_OUTPUT=256,
       LOAD_USB_ROUTES=LOAD_INPUT_MIX|LOAD_OUTPUT_MIX|LOAD_SEND_OUTPUT };
#if COMPUTE_ADAPTIVE
#if COMPUTE_M7
static unsigned usb_services_for(unsigned load,unsigned send,unsigned ret)
{
    if ((load&LOAD_IN) && send==SEND_OUTPUT) load|=LOAD_SEND_OUTPUT;
    if (load&LOAD_OUT)
        load|=ret==RETURN_INPUT ? LOAD_INPUT_MIX : ret==RETURN_OUTPUT ? LOAD_OUTPUT_MIX : 0;
    return load;
}
static unsigned usb_services(unsigned load) { return usb_services_for(load,send_gated,usb_return); }
#else
static unsigned usb_services(unsigned load) { return load; }
#endif
// Only the foreground commits services. USB can request a new alternate
// setting from TIMER5 while a graph transaction is draining the old route.
static unsigned adaptive_services;
static volatile unsigned adaptive_usb_request;
static int adaptive_admit(unsigned services);
static volatile int adaptive_busy;
#if COMPUTE_FAST_ALNK
static int legacy_analogue(void)
{
    return !compute_modern && !adaptive_usb_request && !usb_audio.capture.enabled &&
           !usb_audio.playback.enabled && !(adaptive_services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) &&
           !tuning && !reamp;
}
static int ac_eligible(void)
{
    return legacy_analogue() && !admission_frame && worker_online();
}
static int startup_eligible(unsigned id)
{
    if (!legacy_analogue() || modes[id].rate!=48000 || modes[id].frames>32) return 0;
    // Include the measured cold admission start at 32. Empty RAW THRU
    // has no LLFX dispatch and never needs the handoff.
    return admission_frame || (modes[id].frames<=16 && (guitar_route.count || guitar_route.scratch));
}
#endif
static void adaptive_reset_usb_epoch(void)
{
    usb_audio.clock.anchored = 0;
    if (!usb_audio.capture.enabled) usb_audio.cadence = 0;
    UsbStream *streams[] = {&usb_audio.capture, &usb_audio.playback};
    for (unsigned i = 0; i < 2; ++i)
        usb_stream_set(streams[i], streams[i]->rate, streams[i]->enabled);
}
#else
static volatile unsigned m3_response[32 + LOAD_EFFECTS];
#endif
static unsigned processed_load;

static unsigned m3_load(void)
{
    unsigned load = 0;
#if COMPUTE_M4
    if (guitar_route.count || guitar_route.scratch) load = LOAD_EFFECTS;
#endif
    return load | (gate.enabled ? LOAD_GATE : 0) | (tuning ? LOAD_TUNER : 0) |
           (usb_audio.capture.enabled ? LOAD_IN : 0) |
           (usb_audio.playback.enabled ? LOAD_OUT : 0) | (reamp ? LOAD_REAMP : 0);
}
static int m3_available(void)
{
    return
#if !COMPUTE_ADAPTIVE
           active_mode == BOOT_MODE &&
#endif
           active_mode >= 0 && dma.mode && dma.mode->rate == 48000 &&
#if COMPUTE_ADAPTIVE
           active_mode < MODE_COUNT;
#elif COMPUTE_M5
           (dma.mode->frames == 16 || dma.mode->frames == 32 || dma.mode->frames == 64);
#else
           dma.mode->frames == 16;
#endif
}

// Experimental admission. A known over-budget response rejects reactivation;
// physical boundary timing and qualification are tracked independently by M2.
static int m3_admit(unsigned load)
{
#if COMPUTE_ADAPTIVE
    return (m3_available() || adaptive_busy) && adaptive_admit(load);
#else
    return m3_available() && m3_response[load] <= dma.mode->period_ticks * 7 / 10;
#endif
}

static void m3_record_response(unsigned ticks)
{
#if COMPUTE_ADAPTIVE
    (void)ticks; // The adaptive profile observes the complete paired IRQ below the SDK.
#else
    if (ticks > m3_response[processed_load]) m3_response[processed_load] = ticks;
#endif
}

#if COMPUTE_WET
static unsigned wet_slice_room(void);
static int wet_returns_active(void);
static const int32_t *wet_finish(const int32_t *dry, int32_t *tx, unsigned frames, int guitar);
#endif

#if COMPUTE_M7
// Dezipper bypass and scene changes in the processed-minus-input
// signal. The dry input continues sample-for-sample and DSP runs only once.
enum { SCENE_RAMP_SHIFT=7, SCENE_RAMP_FRAMES=1<<SCENE_RAMP_SHIFT };
static int scene_arm, scene_left;
static int32_t scene_last[2], scene_delta[2];

static __attribute__((noinline,minsize)) void scene_correct(const int32_t *input, const int32_t *mix,
                                                               int32_t *out, unsigned frames)
{
    if (scene_arm) {
        for (unsigned ch=0; ch<2; ++ch)
            scene_delta[ch]=scene_last[ch]-(mix==input ? 0 : mix[ch]-pcm24(input[ch]));
        scene_arm=0;
        scene_left=SCENE_RAMP_FRAMES;
    }
    // The correction is on the first live IRQ after publication. Hoist
    // both channel constants out of the loop. Retain the split product
    // and floor for negative deltas, including headroom above PCM24.
    int left=scene_left;
    for (unsigned ch=0;ch<2;++ch) {
        int whole=scene_delta[ch]>>SCENE_RAMP_SHIFT;
        int part=scene_delta[ch]&(SCENE_RAMP_FRAMES-1);
        int n=left;
        for (unsigned j=ch;j<2*frames;j+=2) {
            int correction=whole*n+((part*n)>>SCENE_RAMP_SHIFT);
            int x=(mix==input ? pcm24(mix[j]) : mix[j])+correction;
            out[j]=x>=LLFX_BUS_FS ? LLFX_BUS_FS-1 : x < -LLFX_BUS_FS ? -LLFX_BUS_FS : x;
            if (n) --n;
        }
    }
    scene_left=frames<(unsigned)left ? left-(int)frames : 0;
}

static const int32_t *scene_transition(const int32_t *input, const int32_t *mix, int32_t *out, unsigned frames)
{
    if (scene_arm || scene_left) {
        scene_correct(input,mix,out,frames);
        mix=out;
    }
    for (unsigned ch=0; ch<2; ++ch) {
        unsigned last=(frames-1)*2+ch;
        scene_last[ch]=mix==input ? 0 : mix[last]-pcm24(input[last]);
    }
    return mix;
}

// CPU0 only. A negative count disables the detector until a scene needs saving.
enum { LLP_QUIET_FRAMES = 3 * 48000, LLP_MAX_QUIET = 48 * 65535 + 2 * 128 };
static volatile int llp_quiet_frames = -1;
// Observe a gap on both sides of the graph before an optional restart.
enum { DMA_QUIET_FRAMES=32*48 };
static volatile int dma_quiet_frames=-1;
// Zero outside Keep Last State's pending window. Legacy scene persistence
// retains its original threshold.
static unsigned llp_work_quiet_limit;
static volatile unsigned llp_work_parking;

static void llp_observe_audio(const int32_t *input, const int32_t *mix, unsigned words)
{
    int save=llp_quiet_frames>=0;
    if (!save && dma_quiet_frames<0) return;
    int limit=save ? (llp_work_quiet_limit ? llp_work_quiet_limit : 512) : 4096;
    int raw_limit=limit;
    for (unsigned i=0; i<words; ++i) {
        int a=pcm24(input[i]), b=mix==input ? a : mix[i];
        if (a < -raw_limit || a > raw_limit || b < -limit || b > limit) {
            if (save) {
                llp_quiet_frames=0;
                save=0;
            }
            if (dma_quiet_frames<0) return;
            // Only DMA can discount raw noise. AUTO already tracks the
            // floor and holds an onset for 20 ms. At <= 0.1 gain even
            // 32768 input counts fall below 4096 after the gate. Keep
            // the mix limit for generators, tails and raw sidechains.
            limit=4096;
            raw_limit=(processed_load&LOAD_GATE) && !(gate.threshold|gate.prime|gate.open|gate.hold) &&
                gate.gain<=.1f ? 32768 : limit;
            if (a < -raw_limit || a > raw_limit || b < -limit || b > limit) {
                dma_quiet_frames=0;
                return;
            }
        }
    }
    if (save && llp_quiet_frames < LLP_MAX_QUIET) llp_quiet_frames += words/2;
    if (dma_quiet_frames>=0 && dma_quiet_frames<DMA_QUIET_FRAMES)
        dma_quiet_frames+=words/2;
}
#endif

static inline __attribute__((always_inline)) void usb_send_pcm(
    const int32_t *src,uint32_t *packet,unsigned frames,int headroom)
{
    for (unsigned i=0;i<frames;++i) {
        int32_t left=src[2*i], right=src[2*i+1];
        if (headroom) { left=audio_clip24(left); right=audio_clip24(right); }
        packet[i]=(uint16_t)(left>>8) | (uint32_t)(uint16_t)(right>>8)<<16;
    }
    usb_push(&usb_audio.capture,packet,frames);
}

#if COMPUTE_M7
static __attribute__((noinline,section(".xip_cold"))) const int32_t *usb_mix_pcm(
    const int32_t *src,int32_t *tx,uint32_t *packet,unsigned frames,int input)
{
    if (!usb_take_ready(&usb_audio.playback,packet,frames)) return src;
    for (unsigned i=0;i<frames;++i) {
        // Only DMA words require sign extension. Keep the processed
        // signal's headroom until the physical Master applies gain.
        int32_t left=src[2*i], right=src[2*i+1];
        if (src!=tx) { left=pcm24(left); right=pcm24(right); }
        left+=(int16_t)packet[i]*256;
        right+=(int16_t)(packet[i]>>16)*256;
        // Preserve the EQ bound through the largest Master gain.
        const int hi=input ? 8388607 : 536870912;
        const int lo=input ? -8388608 : -536870912;
        tx[2*i]=left>hi ? hi : left<lo ? lo : left;
        tx[2*i+1]=right>hi ? hi : right<lo ? lo : right;
    }
    return tx;
}

static __attribute__((noinline,section(".xip_cold"))) const int32_t *usb_output(
    const int32_t *rx,int32_t *tx,uint32_t *packet,unsigned frames,unsigned routes)
{
    if ((processed_load&(LOAD_IN|LOAD_SEND_OUTPUT))==(LOAD_IN|LOAD_SEND_OUTPUT) && !(routes&1))
        usb_send_pcm(rx,packet,frames,rx==tx);
    if ((processed_load&(LOAD_OUT|LOAD_OUTPUT_MIX))==(LOAD_OUT|LOAD_OUTPUT_MIX) && !(routes&2))
        return usb_mix_pcm(rx,tx,packet,frames,0);
    return rx;
}
#endif

#if COMPUTE_M7
// A removed owner needs one final update to invalidate queues and clear
// the slice. With no prior or current owner the slice stays empty.
static __attribute__((noinline)) unsigned update_aux(void **previous)
{
    // An active AUX owner takes priority per direction.
    static unsigned xruns[2];
    unsigned routes=0;
    if ((guitar_route.aux[0] || guitar_route.aux[1]) &&
        (processed_load & (LOAD_EFFECTS|LOAD_REAMP|LOAD_TUNER))==LOAD_EFFECTS)
        routes=fx_aux_routes();
    if (routes || previous[0] || previous[1]) {
        for (unsigned j=0;j<2;++j) {
            UsbStream *stream=j ? &usb_audio.playback : &usb_audio.capture;
            void *owner=routes & (1u<<j) ? guitar_route.aux[j] : NULL;
            if ((owner!=previous[j] || (owner && xruns[j]!=stream->overruns)) && stream->enabled)
                stream->recover=1; // TIMER5 invalidates both queues and outstanding CPU1 jobs
            xruns[j]=stream->overruns;
            previous[j]=owner;
        }
    }
    aux_slice.send=(routes&1) && (processed_load&LOAD_IN) && !usb_audio.capture.recover ?
        aux_pcm[0] : NULL;
    aux_slice.send_valid=aux_slice.send && usb_audio.capture.playing;
    aux_slice.input=NULL;
    return routes;
}

// Both the tuner and the admission pass read at most one stereo slice.
static const int32_t slice_silence[2*EFFECT_FRAMES];
#endif
#if COMPUTE_BLE
__attribute__((noinline,aligned(32)))
#endif
static void m3_slice(Master *m, const int32_t *rx, int32_t *tx, unsigned words)
{
    unsigned frames = words / 2;
    const int32_t *raw = rx;
#if COMPUTE_ADAPTIVE
    // Reamp off can make a previously skipped effect route expensive. Keep
    // the committed output route until that request has been budgeted.
    processed_load = adaptive_services;
#if COMPUTE_M7
    if (tuning) processed_load |= LOAD_TUNER;
#endif
    if (!usb_audio.capture.enabled) processed_load &= ~LOAD_IN;
    if (!usb_audio.playback.enabled) processed_load &= ~LOAD_OUT;
    if (guitar_route.count || guitar_route.scratch) processed_load |= LOAD_EFFECTS;
#else
    processed_load = m3_available() ? m3_load() : 0;
#endif
#if COMPUTE_M7
    const int32_t *instrument=processed_load & LOAD_TUNER ? slice_silence : raw;
    unsigned listeners=(processed_load & LOAD_REAMP) ? 0 : guitar_route.attack_listeners;
    unsigned auto_mode=auto_tap.mode;
    if (listeners | input_onset | (auto_mode & AUTO_LISTEN)) fx_input_attack(instrument,frames,listeners);
#endif
    int target = processed_load & LOAD_TUNER ? 0 : RAMP_FRAMES;
    int step = (target > tuner_level) - (target < tuner_level);
    if (processed_load & LOAD_TUNER) tuner_tap(&tuner, raw, frames);
    if (processed_load & LOAD_GATE) {
        gate_process(&gate, raw, raw, tx, frames);
        rx = tx;
    }
    if (gate_listening
#if COMPUTE_M7
        && !admission_frame
#endif
    ) gate_listen(&gate_learn,(processed_load & LOAD_GATE) ? NULL : raw,gate.envelope,frames);
    uint32_t packet[16]; // USB processing operates on at most 16 stereo frames per call.
#if COMPUTE_M7
    static void *previous[2];
    unsigned routes=0;
    if (guitar_route.aux[0] || guitar_route.aux[1] || previous[0] || previous[1])
        routes=update_aux(previous);
    if (!(routes&1) && !(processed_load&LOAD_SEND_OUTPUT))
#endif
    if (processed_load & LOAD_IN)
        usb_send_pcm(send_gated ? rx : raw,packet,frames,0);
    if (processed_load & LOAD_OUT)
#if COMPUTE_WET
        {
#if COMPUTE_M7
            if (routes&2) {
                if (usb_take_ready(&usb_audio.playback,packet,frames)) {
                    for (unsigned i=0;i<frames;++i) {
                        aux_pcm[1][2*i]=(int16_t)packet[i]*256;
                        aux_pcm[1][2*i+1]=(int16_t)(packet[i]>>16)*256;
                    }
                    aux_slice.input=aux_pcm[1];
                }
            } else if (processed_load&LOAD_INPUT_MIX)
                rx=usb_mix_pcm(rx,tx,packet,frames,1);
            else if (!(processed_load&LOAD_OUTPUT_MIX))
                usb_take_ready(&usb_audio.playback, processed_load & LOAD_REAMP ? packet : NULL,frames);
#else
            usb_take_ready(&usb_audio.playback, processed_load & LOAD_REAMP ? packet : 0, frames);
#endif
        }
#else
        usb_convert(&usb_audio.playback, packet, frames,
                    usb_audio.playback.rate / usb_audio.clock.core_hz);
#endif
#if COMPUTE_M7
    if ((auto_mode & AUTO_RAMP) && !(processed_load & LOAD_REAMP)) {
        auto_tap_fade(rx,tx,frames);
        rx=tx;
    }
    if (processed_load & LOAD_TUNER) rx=slice_silence;
#endif
    if (processed_load & LOAD_REAMP) {
        for (unsigned i = 0; i < frames; ++i) {
            uint32_t v = processed_load & LOAD_OUT ? packet[i] : 0;
            tx[2*i] = (int16_t)v * 256;
            tx[2*i+1] = (int16_t)(v >> 16) * 256;
        }
        rx = tx;
    }
#if COMPUTE_M4
    else if (processed_load & LOAD_EFFECTS) {
#if COMPUTE_M7
        if (guitar_route.raw_input) {
            raw_input_slice=instrument;
            effect_chain_process(&guitar_route,rx,tx,frames);
            raw_input_slice=NULL;
        } else effect_chain_process(&guitar_route,rx,tx,frames);
#else
        effect_route_process(&guitar_route, rx, tx, frames);
#endif
        rx = tx;
    }
#endif
#if COMPUTE_WET
    // Detached tails can be the first processor to consume the raw DMA words.
    if (rx==raw && wet_returns_active()) {
        for (unsigned i=0;i<words;++i) tx[i]=pcm24(raw[i]);
        rx=tx;
    }
    rx = wet_finish(rx, tx, frames, !(processed_load & LOAD_REAMP));
#endif
#if COMPUTE_M7
    if (aux_slice.send) usb_send_pcm(aux_pcm[0],packet,frames,0);
    rx=scene_transition(raw,rx,tx,frames);
    llp_observe_audio(raw, rx, words);
    if ((master_eq_request != master_eq_applied || eq_active(&master_eq)) && !admission_frame)
        rx=master_eq_process(rx,tx,frames,rx==raw);
    // Tap before monitoring and analog volume. Reuse packet only after
    // capture has copied it, so duplex never loops the monitor into SEND.
    if (processed_load&(LOAD_SEND_OUTPUT|LOAD_OUTPUT_MIX)) {
        rx=usb_output(rx,tx,packet,frames,routes);
    }
#endif
    // Fade after route selection so the physical outputs also mute during monitoring.
    // Master still tracks knob movements and detects clipping on the audible signal.
#if COMPUTE_M7
    // The graph receives silence immediately. Fade from its previous output
    // sample so cutting its input or muting a generator cannot add a step.
    if (target) {
        tuner_output_last[0]=rx==raw ? pcm24(rx[words-2]) : rx[words-2];
        tuner_output_last[1]=rx==raw ? pcm24(rx[words-1]) : rx[words-1];
    }
#endif
    if (target != RAMP_FRAMES || tuner_level != RAMP_FRAMES) {
        if (!tuner_level && !target) {
            for (unsigned i = 0; i < words; ++i) tx[i] = 0;
        } else {
            for (unsigned i = 0; i < words; i += 2) {
                if (tuner_level != target) tuner_level += step;
#if COMPUTE_M7
                const int32_t *source=target ? rx+i : tuner_output_last;
                for (unsigned ch=0;ch<2;++ch) {
                    int sample=target && rx==raw ? pcm24(source[ch]) : source[ch];
                    tx[i+ch]=(int)((int64_t)sample*tuner_level/RAMP_FRAMES);
                }
#else
                const int32_t *source=rx+i;
                tx[i] = tuner_scale(source[0], tuner_level);
                tx[i+1] = tuner_scale(source[1], tuner_level);
#endif
            }
        }
        rx = tx;
    }
#if COMPUTE_WET || COMPUTE_M7
    if (rx==tx) graph_transfer(m,tx,words);
    else
#endif
    raw_transfer(m, rx, tx, words);
#if COMPUTE_M7
    clock_frame+=frames;
    unsigned phase=clock_phase+frames*master_bpm;
    clock_phase=phase>=CLOCK_BEAT ? phase-CLOCK_BEAT : phase;
#endif
}

#if COMPUTE_M7
static __attribute__((noinline)) void admission_slice(Master *m,const int32_t *rx,int32_t *tx,unsigned frames)
{
    // A failed muted epoch can still need both silent banks and a drain
    // edge. Stop driving the rejected graph while foreground tears it down.
    if (dma.stats->faults!=dma_meter.fault_base) {
        memset(tx,0,2*frames*sizeof *tx);
        return;
    }
    unsigned first=admission_frame-1;
    unsigned offset=(first+(first>>11)*31) & (PROBE_SIGNAL_FRAMES-1);
    admission_frame+=frames;
    if (admission_signal)
        rx=admission_signal==slice_silence ? slice_silence : admission_signal+2*offset;
    m3_slice(m,rx,tx,frames*2);
}
#endif

#if COMPUTE_BLE
#include "dma_slices.h"
#else
void m3_transfer(Master *m, const int32_t *rx, int32_t *tx, unsigned words)
{
#if COMPUTE_WET
    while (words) {
        unsigned frames = words/2, room = wet_slice_room();
        if (!frames || !room) return;
        if (frames > EFFECT_FRAMES) frames = EFFECT_FRAMES;
        if (frames > room) frames = room;
#if COMPUTE_M7
        if (admission_frame) admission_slice(m,rx,tx,frames);
        else
#endif
        m3_slice(m, rx, tx, frames*2);
        rx += frames*2;
        tx += frames*2;
        words -= frames*2;
    }
    return;
#elif COMPUTE_M5
    // Preserve the LLFX ABI and the USB/gate/tuner scratch bounds. Consume
    // each half immediately, passing a short DMA8 half directly to LLFX.
    while (words > EFFECT_FRAMES * SLOTS) {
        m3_slice(m, rx, tx, EFFECT_FRAMES * SLOTS);
        rx += EFFECT_FRAMES * SLOTS;
        tx += EFFECT_FRAMES * SLOTS;
        words -= EFFECT_FRAMES * SLOTS;
    }
#endif
    m3_slice(m, rx, tx, words);
}
#endif
