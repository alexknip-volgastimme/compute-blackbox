// SPDX-License-Identifier: GPL-3.0-only
// CPU0 foreground owns all descriptors. The IRQ sees only the published route.
#include "llfx.h"
#if COMPUTE_M7
#include "split.h"
// Only the paired builds have the expanded application slot.
#ifndef FX_SPL2
#if COMPUTE_UNIFIED
#define FX_SPL2 1
#else
#define FX_SPL2 0
#endif
#endif
// The diagnostic profile owns FFT/Vector from its foreground probes.
#if COMPUTE_UNIFIED && COMPUTE_WET
#define FX_WET_ENVELOPE 1
#include "wet.h"
#else
#define FX_WET_ENVELOPE 0
#endif
#if FX_WET_ENVELOPE && !COMPUTE_HWDSP
#define FX_HARDWARE_FFT 1
#else
#define FX_HARDWARE_FFT 0
#endif
static int fx_exchange(const uint8_t *p) { return FX_SPL2 && p[35]==3; }
static int fx_phased(const uint8_t *p) { return p[35]==2 || fx_exchange(p); }
#include "midi.h"
#include "attack.h"
#include "llfx_category.h"
_Static_assert(LLFX_CAT_COUNT<=64,"category shares a byte with DMA evidence");
static unsigned clock_actual_mhz, clock_domain=360;
static const char *clock_notice;
static void preset_clock_set(unsigned target);
#endif
#ifndef FX_WET_ENVELOPE
#define FX_WET_ENVELOPE 0
#define FX_HARDWARE_FFT 0
#endif

#ifndef COMPUTE_UNIFIED
#define COMPUTE_UNIFIED 0
#endif
#ifndef COMPUTE_M7
#define COMPUTE_M7 0
#endif

#ifndef COMPUTE_M6
#define COMPUTE_M6 0
#endif

enum { FX_SLOTS = COMPUTE_ADAPTIVE ? 16 : 2, FX_BANKS = COMPUTE_ADAPTIVE ? 2 * FX_SLOTS : FX_SLOTS + 1, FX_CAPACITY = COMPUTE_M6 ? 65534 : 4096,
       FX_LEGACY_PARAMS = 8, FX_CONTROL_BYTES = 16, FX_CONTROL_BITS = 8*FX_CONTROL_BYTES,
       LLP_BYPASS_CONTROL = 8, FX_RITMIK_ID = 0x5254414d, FX_STATE = COMPUTE_ADAPTIVE ? 0x3e000 : 512, FX_HEADER = 64, FX_PARAM_SIZE = 16 };
enum { FX_OK, FX_FORMAT, FX_ABI, FX_BOUNDS, FX_CRC, FX_ORDER, FX_MODE,
       // 7..9 are the original Flash protocol errors (m6_store.h).
       FX_STATE_RAM=10, FX_CODE_RAM, FX_INSTANCES, FX_SLOT_USED, FX_PARALLEL,
       FX_NOT_INSTALLED, FX_AUDIO_BUSY, FX_UPDATE_PENDING, FX_INSTANCE_LIMIT=21, FX_AUX_BUSY,
       FX_RESUME_FAILED, FX_STORED_OFFLINE, FX_STORED_REJECTED };
typedef struct {
    const uint8_t *image;
    union {
        LlfxProcess *process;
#if COMPUTE_M7
        LlfxLatencyProcess *process_latency;
        LlfxHeadProcess *head;
#endif
    };
#if COMPUTE_M7
    LlfxTailProcess *tail;
    uint32_t latency_frames;
#endif
#if COMPUTE_ADAPTIVE
    uint32_t crc, ticks8, ticks16, window_ticks[3];
    uint32_t budget_key, budget_frames, budget_peak, budget_previous;
    uint32_t budget_block, budget_epoch;
    uint8_t *state;
#if COMPUTE_M7
    uint8_t value[LLFX_AUX_PORT_BYTES+32];
#else
    uint8_t value[LLFX_SEQUENCE_PATTERNS+sizeof(void *)];
#endif
#if COMPUTE_M7
    uint8_t sync_field, retrig_field, hold_field; // one-based descriptor indices
    uint8_t clock_division, clock_bpm;
    uint8_t contacts;
    uint8_t peak_request, peak_field;
    // A worker cannot borrow the synchronous input_peak pointer.
    union { uint16_t peak_skip, blocked_mode; };
    uint8_t dynamic_latency, foot_cc; // one-based CC field
    uint32_t midi_read, midi_reset;
    uint8_t midi_flags, category:6, hint_hit:1;
    uint8_t free_rate_field;
    uint8_t freeze_foot_field; // one-based, zero for a non-exclusive listener
#endif
#else
    uint8_t value[FX_LEGACY_PARAMS];
    uint32_t state[FX_STATE / 4] __attribute__((aligned(16)));
#endif
} FxInstance;
typedef struct {
    FxInstance *slot[FX_SLOTS];
    unsigned enabled;
    uint8_t parallel;
    // End-exclusive physical positions. Zero mix_code selects legacy A1/B2.
    unsigned pre:5, mid:5, end:5, mix_code:7;
#if COMPUTE_M7
    unsigned mode:2, manual:1;
    uint8_t mix[4];
#endif
#if COMPUTE_WET
    // Transaction-local. Only explicit removal/replacement cancels spillover.
    uint32_t retire;
#endif
} FxSetup;
static FxSetup fx_live;
static unsigned route_mid(const FxSetup *g) { return g->mix_code ? g->mid : 1; }
static inline unsigned route_end(const FxSetup *g) { return g->mix_code ? g->end : 2; }
static inline unsigned route_balance(const FxSetup *g) { return g->mix_code ? g->mix_code-1 : 50; }

#if COMPUTE_M7
static void route_defaults(FxSetup *g,unsigned mode)
{
    g->mode=mode;
    if (g->manual) return;
    if (mode==ROUTE_LR) memcpy(g->mix,(uint8_t[]){100,0,100,200},4);
    else memcpy(g->mix,(uint8_t[]){50,100,50,100},4);
}
static struct EffectGains route_gains(const FxSetup *g)
{
    unsigned b=route_balance(g);
    return effect_gains(g->mode ? g->mix : (const uint8_t[]){100-b,100,b,100});
}
#endif
#if COMPUTE_WET
typedef struct { uint16_t q[2]; } TailLevel;
static TailLevel route_level(const FxSetup *g,const FxInstance *inst)
{
#if COMPUTE_M7
    if (g->parallel)
        for (unsigned i=g->pre;i<route_end(g);++i)
            if (g->slot[i]==inst) {
                unsigned k=i<route_mid(g) ? 0 : 2;
                struct EffectGains gains=route_gains(g);
                return (TailLevel){{gains.q[k],gains.q[k+1]}};
            }
#else
    (void)g; (void)inst;
#endif
    return (TailLevel){{16384,16384}};
}
#endif
#if COMPUTE_ADAPTIVE
static unsigned control_epoch=1;
static volatile uint8_t budget_changed;
static __attribute__((noinline,minsize)) void fx_controls_written(void)
{
    ++control_epoch;
    budget_changed|=1;
}
#endif
#if COMPUTE_M7
static unsigned tap_mode;
static float samples_per_tick=30000.f/LLFX_DEFAULT_BPM;
static void fx_set_tempo(unsigned bpm)
{
    if (master_bpm!=bpm) fx_controls_written();
    master_bpm=bpm;
    samples_per_tick=30000.f/bpm;
}

static void fx_graph_tempo(const FxSetup *g)
{
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (g->slot[i]) g->slot[i]->value[LLFX_BPM]=master_bpm;
}

#endif
#if COMPUTE_ADAPTIVE
static uint8_t fx_state_pool[FX_STATE] __attribute__((aligned(16), section(".fx_pool")));
static FxInstance fx_instances[FX_BANKS] __attribute__((section(".fx_states")));
#else
static FxInstance fx_instances[FX_BANKS];
#endif
#if COMPUTE_M7
// The foreground cache occupies only the high end of the transfer arena.
// Large reads and uploads invalidate it before their first overlapping write.
// The directory generation remains authoritative across mounts.
enum { MICRO_USERS=68 };
enum { MICRO_USER=128 };
typedef struct {
    uint32_t id, schema, resource;
    uint8_t count, resource_kind, reserved[2];
    char name[16];
    uint8_t values[64];
} MicroRecord;
typedef struct { MicroRecord rows[MICRO_USERS]; } MicroBank;
enum { MICRO_START=(FX_CAPACITY-sizeof(MicroBank))&~3u };
static union {
    uint8_t transfer[FX_CAPACITY];
    struct { uint8_t prefix[MICRO_START]; MicroBank bank; } preview;
} fx_staging;
#define fx_transfer fx_staging.transfer
// Even an empty-bank lookup must never overwrite an in-progress upload.
static struct { unsigned count; MicroRecord *rows; } micro_bank={0,fx_staging.preview.bank.rows};
static int micro_cached;
#else
static uint8_t fx_transfer[FX_CAPACITY];
#endif
#if COMPUTE_M6
extern uint8_t _llfx_banks[];
#ifndef FX_POOL_BYTES
extern char _llfx_end[];
#define FX_POOL_BYTES ((uintptr_t)_llfx_end - (uintptr_t)_llfx_banks)
#endif
#else
extern uint8_t _llfx_banks[FX_BANKS][FX_CAPACITY];
#endif
static unsigned fx_route_bank;
typedef union {
    EffectInstance alignment;
    uint8_t bytes[FX_SLOTS*sizeof(EffectInstance) + EFFECT_FRAMES*2*sizeof(int32_t)];
} FxRouteStorage;
// effect_route_prepare fills the inactive bank before publishing it.
#if COMPUTE_M7
// The IRQ runs just one published bank. Share the temporary mix buffer,
// keeping independent alignment histories for admission and rollback.
static struct {
    EffectInstance active[2][FX_SLOTS];
    int32_t history[2][16], scratch[EFFECT_FRAMES*2];
} fx_routes __attribute__((section(".noinit")));
_Static_assert(sizeof fx_routes==2*sizeof(FxRouteStorage),"parallel storage budget");
#else
static FxRouteStorage fx_routes[2];
#endif

static __attribute__((noinline,minsize)) unsigned fx_u16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static __attribute__((noinline)) uint32_t fx_u32(const uint8_t *p) { return fx_u16(p) | (uint32_t)fx_u16(p+2) << 16; }
static __attribute__((noinline,minsize)) const uint8_t *fx_param(const uint8_t *image, unsigned index)
{
    if (image[6]>=4) return image + FX_HEADER + 4 + index*24;
    return image + FX_HEADER + index * FX_PARAM_SIZE;
}

static __attribute__((noinline,minsize)) const uint8_t *fx_payload(const uint8_t *image)
{
    if (image[6]<4) return fx_param(image,image[32]);
    unsigned end=68+24*image[32]+fx_u32(image+64);
    return image+((end+15u)&~15u);
}

#if COMPUTE_M7
static int fx_dynamic_latency(const uint8_t *image)
{
    // Called only after validating the code range and entry offset.
    return image[6]>=4 && !image[35] && fx_u16(image+28)>=16 &&
        !memcmp(fx_payload(image),LLFX_LATENCY_TAG,16);
}
#endif

static __attribute__((noinline,minsize)) unsigned fx_state_bytes(const uint8_t *image)
{
    return fx_u16(image+26) | fx_u16(image+38) << 16;
}

#include "levels.h"
typedef struct { unsigned min, max, initial, step, unit; } FxControl;
static __attribute__((noinline,minsize)) FxControl fx_control(const uint8_t *image, unsigned field)
{
    const uint8_t *p = fx_param(image, field);
    if (image[6]>=4) return (FxControl){fx_u16(p+12),fx_u16(p+14),fx_u16(p+16),p[18],p[19]};
    if (image[6] >= 2)
        return (FxControl){fx_u16(p+8), fx_u16(p+10), fx_u16(p+12), p[14], p[15]};
    return (FxControl){p[12], p[13], p[14], p[15], 0};
}

// 96 ticks per quarter makes every supported division integral.
static const struct { char label[6]; uint16_t ticks; float hz_per_bpm; } divisions[] = {
    {"OFF",0,0.f},
    {"1/1",384,96.f/(60.f*384)},
    {"1/2",192,96.f/(60.f*192)},
    {"1/4",96,96.f/(60.f*96)},
    {"1/8",48,96.f/(60.f*48)},
    {"1/16",24,96.f/(60.f*24)},
    {"1/32",12,96.f/(60.f*12)},
    {"1/1T",256,96.f/(60.f*256)},
    {"1/2T",128,96.f/(60.f*128)},
    {"1/4T",64,96.f/(60.f*64)},
    {"1/8T",32,96.f/(60.f*32)},
    {"1/16T",16,96.f/(60.f*16)},
    {"1/32T",8,96.f/(60.f*8)},
    {"1/1D",576,96.f/(60.f*576)},
    {"1/2D",288,96.f/(60.f*288)},
    {"1/4D",144,96.f/(60.f*144)},
    {"1/8D",72,96.f/(60.f*72)},
    {"1/16D",36,96.f/(60.f*36)},
    {"1/32D",18,96.f/(60.f*18)},
};

// Foreground display and editor requests only. Compact u16 entries retain
// the exact knob positions used by the DSP and MIDI learn.
static const char *fx_physical_label(unsigned unit,unsigned value)
{
    static char label[12];
    unsigned whole=unit==LLFX_UNIT_HZ_TABLE ? value/100 : value;
    char *p=label+5;
    do { *--p='0'+whole%10; whole/=10; } while (whole);
    unsigned n=(unsigned)(label+5-p);
    for (unsigned i=0;i<n;++i) label[i]=p[i];
    if (unit==LLFX_UNIT_HZ_TABLE) {
        label[n++]='.'; label[n++]='0'+value/10%10; label[n++]='0'+value%10;
        memcpy(label+n," Hz",4);
    } else memcpy(label+n," ms",4);
    return label;
}

static int fx_sequence(const uint8_t *image) { return image[33]==4 || image[33]==6; }
enum { FX_SNAPSHOT32=64, FX_SNAPSHOT64=32 };
// Two versions of the fixed eight-frame NAM CPU1 contract.
static int fx_nam(const uint8_t *image) { return image[33]==5 || image[33]==7; }

static unsigned fx_service_shift(const uint8_t *image) { return image[4]&FX_SNAPSHOT64; }
static unsigned fx_bit(const uint8_t *d) { return d[0] | ((d[1]&224u)<<3); }
static unsigned fx_width(const uint8_t *d) { return d[1]&31; }
static int fx_wide(const uint8_t *image) { return (image[4]&FX_SNAPSHOT32)!=0; }

static __attribute__((noinline,minsize)) unsigned fx_snapshot_bytes(const uint8_t *image)
{
    return fx_wide(image) ? LLFX_SNAPSHOT32_BYTES+fx_service_shift(image) : fx_sequence(image) ? LLFX_SEQUENCE_BYTES :
           image[6]==1 ? 8 : FX_CONTROL_BYTES;
}

static __attribute__((noinline,minsize)) unsigned fx_parameter_offset(const uint8_t *image)
{
    return fx_wide(image) || fx_sequence(image) ? LLFX_PROCESS_BYTES : 0;
}

#include "llfx_scales.h"

static const char *fx_choice(const uint8_t *image, unsigned field, unsigned value)
{
    static const char tail_names[2][12]={"Off","On"};
    unsigned unit=fx_control(image,field).unit;
    if (unit==LLFX_UNIT_SYNC_ENABLE) {
        static const char toggle[2][12]={"OFF","ON"};
        return toggle[!!value];
    }
    if (unit==LLFX_UNIT_SYNC && value<19) return divisions[value].label;
    static const char modes[3][12]={"OFF","ON","TAP"};
    if (unit==LLFX_UNIT_RETRIG && fx_control(image,field).max==2 && value<3) return modes[value];
    if ((unit==LLFX_UNIT_TAILS || unit==LLFX_UNIT_HOLD || unit==LLFX_UNIT_RETRIG) && value<2) return tail_names[value];
    if (image[6]<4) return 0;
    const uint8_t *d=fx_param(image,field);
    unsigned offset=fx_u16(d+22);
    if (!offset || value<fx_u16(d+12) || value>fx_u16(d+14)) return 0;
    unsigned index=(value-fx_u16(d+12))/d[18];
    if (image[6]>=5 && (offset&0x8000))
        return fx_scale_label(fx_param(image,image[32])+(offset&32767)-1,index);
    const uint8_t *table=fx_param(image,image[32])+offset-1;
    if (unit>=LLFX_UNIT_HZ_TABLE) {
        unsigned physical=fx_u16(table+2*index);
        static const char sync_label[12]="SYNC";
        if (fx_sequence(image) && unit==LLFX_UNIT_HZ_TABLE && !index && !physical) return sync_label;
        return fx_physical_label(unit,physical);
    }
    return (const char *)table+12*index;
}

static unsigned fx_packed_get(const uint8_t *image, const uint8_t *values, unsigned field)
{
    const uint8_t *d=fx_param(image,field);
    return llfx_bits(values,fx_bit(d+20),fx_width(d+20));
}

static __attribute__((noinline,minsize)) unsigned fx_get(const FxInstance *inst, unsigned field)
{
    if (inst->image[6]>=4) return fx_packed_get(inst->image,inst->value+fx_parameter_offset(inst->image),field);
    return inst->image[6] >= 2 ? fx_u16(inst->value+2*field) : inst->value[field];
}

#if COMPUTE_M7
static const uint8_t *fx_metadata(const uint8_t *p);
// ABI 1.4 opt-in: the SDK reserves this trailing SETUP pair.
static unsigned fx_foot_fields(const uint8_t *p)
{
    unsigned n=p[32];
    if (p[6]>=5 && n && fx_control(p,n-1).unit==LLFX_UNIT_SYNC_ENABLE) --n;
    if (p[6]<4 || p[33]<2 || n<2 || memcmp(fx_param(p,n-2),"FOOT SOURCE",12) ||
        memcmp(fx_param(p,n-1),"FOOT CC",8)) return 0;
    FxControl a=fx_control(p,n-2), b=fx_control(p,n-1);
    return !a.unit && !b.unit && !a.min && !b.min && a.step==1 && b.step==1 &&
           a.max==3 && b.max==127 ? n : 0;
}
#include "pitsch_controls.h"
#include "llfx_metadata.h"
static int32_t sidechain_peaks[EFFECT_FRAMES] __attribute__((section(".fx_states")));

// Compatibility for already released binaries with an undocumented port.
static void fx_bind_sidechain(FxInstance *inst)
{
    const uint8_t *image=inst->image, *meta=fx_metadata(image);
    if (fx_exchange(image)) return;
    if (meta) {
        inst->peak_request=meta[4];
        inst->peak_field=meta[5];
        inst->peak_skip=fx_u16(meta+6);
    } else if (image[33]==2 && fx_u32(image+12)==0x53544d56) {
        unsigned version=fx_u32(image+16);
        inst->peak_request=version==2 || version==3;
        if (version==3) {inst->peak_field=3; inst->peak_skip=201;}
    }
    if (inst->peak_request) {
        const int32_t *peaks=sidechain_peaks;
        memcpy(inst->value+24,&peaks,sizeof peaks);
    }
}
static struct {
    float fast, slow;
    unsigned cooldown;
    uint8_t armed;
} attack_detector;

// Inspect the published route before gate or in-place processing can touch RX.
static __attribute__((noinline)) void fx_input_attack(const int32_t *raw,unsigned frames,unsigned listeners)
{
    int listen=0, capture=0;
    while (listeners) {
        unsigned i=__builtin_ctz(listeners);
        listeners &= listeners-1;
        FxInstance *inst=guitar_route.active[i].state;
        if (inst->peak_request) capture |= !inst->peak_field || fx_get(inst,inst->peak_field-1)!=inst->peak_skip;
        if (inst->retrig_field && fx_get(inst,inst->retrig_field-1)==1) {
            listen=1;
        }
    }
    if (capture) for (unsigned i=0;i<frames;++i) {
        int l=pcm24(raw[2*i]), r=pcm24(raw[2*i+1]);
        if (l<0) l=-l;
        if (r<0) r=-r;
        sidechain_peaks[i]=l>r ? l : r;
    }
    if (!listen && !(auto_tap.mode & AUTO_LISTEN)) {
        input_onset=0;
        return;
    }
    if (!input_onset) {
        attack_detector.fast=attack_detector.slow=0;
        attack_detector.armed=1;
        attack_detector.cooldown=0;
    }
    input_onset=255;
    for (unsigned i=0;i<frames;++i) {
        int32_t pcm[2]={pcm24(raw[2*i]),pcm24(raw[2*i+1])};
        if (llfx_attack(pcm,&attack_detector.fast,&attack_detector.slow,&attack_detector.cooldown,&attack_detector.armed)) {
            if (listen) input_onset=i+1;
            if ((auto_tap.mode & AUTO_LISTEN)) {
                auto_tap.onset_frame=clock_frame+i;
                auto_tap.pending=1;
            }
            attack_detector.armed=0;
            attack_detector.cooldown=LLFX_ATTACK_COOLDOWN;
        }
    }
}

// Refresh only timing-dependent instances. Slow control math runs once per
// division/BPM change. Worker jobs take their own immutable host snapshot.
static void fx_clock_snapshot(FxInstance *inst)
{
    uint8_t *p=inst->value;
    unsigned div=inst->sync_field ? fx_get(inst,inst->sync_field-1) : 0;
    if (div>18 || (inst->free_rate_field && !!fx_get(inst,inst->free_rate_field-1)==fx_sequence(inst->image))) div=0;
    if (inst->clock_division!=div || inst->clock_bpm!=master_bpm) {
        float hz=divisions[div].hz_per_bpm*master_bpm;
        float frames=samples_per_tick*divisions[div].ticks;
        __builtin_memcpy(p+LLFX_SYNC_HZ,&hz,4);
        __builtin_memcpy(p+LLFX_SYNC_FRAMES,&frames,4);
        inst->clock_bpm=master_bpm;
        inst->clock_division=div;
    }
    uint32_t frame=clock_frame, phase=clock_phase;
    __builtin_memcpy(p+LLFX_AUDIO_FRAME,&frame,4);
    __builtin_memcpy(p+LLFX_BEAT_PHASE,&phase,4);
}

// Caller holds the audio IRQ lock. Other event sources may use the same path.
static void fx_retrig(void)
{
    uint32_t retrig_frame=clock_frame;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=fx_live.slot[i];
        if ((fx_live.enabled & (1u<<i)) && inst && inst->retrig_field &&
            fx_get(inst,inst->retrig_field-1)) {
            ++inst->value[LLFX_RETRIG_SEQ];
            memcpy(inst->value+LLFX_RETRIG_FRAME,&retrig_frame,4);
        }
    }
}

enum { FX_FOOT_RELEASE, FX_FOOT_PRESS };
static uint8_t fx_foot_epoch; // Invalidates a panel gesture when its targets change.

// Foreground only, with the audio IRQ masked. Only transitions of the
// combined switch reach LLFX latch and momentary logic.
static void fx_contact(FxInstance *inst,unsigned mask,int pressed,int cancel)
{
    unsigned old=inst->contacts;
    if (cancel && mask==7 && inst->foot_cc && !old) ++inst->value[LLFX_HOLD_CANCEL];
    inst->contacts=pressed ? old|mask : old&~mask;
    if (!old && pressed) {
        ++inst->value[LLFX_FOOT_PRESSES];
        inst->value[LLFX_FOOT_HELD]|=1;
    } else if (old && !inst->contacts) {
        inst->value[LLFX_FOOT_HELD]&=~1u;
        if (cancel) ++inst->value[LLFX_HOLD_CANCEL];
    }
}

static void fx_drop_contacts(unsigned mask)
{
    if (mask&1) ++fx_foot_epoch;
    fm1_irq_off();
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (fx_live.slot[i]) fx_contact(fx_live.slot[i],mask,0,mask!=1);
    fm1_irq_on();
}

static unsigned fx_foot(unsigned foot, unsigned event)
{
    if (foot==LLFX_FOOT_DOWN || (event==FX_FOOT_PRESS && tap_mode)) return 0;
    unsigned claimed=0;
    fm1_irq_off();
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=fx_live.slot[i];
        if (!inst || inst->image[33]<2) continue;
        if (event==FX_FOOT_PRESS) {
            if (!(fx_live.enabled & (1u<<i))) continue;
            if (inst->foot_cc && (fx_get(inst,inst->foot_cc-2)&1)) continue;
            fx_contact(inst,1,1,0);
            unsigned hold_retrig=fx_seq_ref(inst,3);
            if (!fx_seq_ref(inst,0) &&
                ((hold_retrig && fx_get(inst,hold_retrig-1)) ||
                 (inst->hold_field && fx_display_value(inst,inst->hold_field-1)) ||
                 (inst->freeze_foot_field && fx_get(inst,inst->freeze_foot_field-1)==2))) claimed=1;
        } else fx_contact(inst,1,0,0);
    }
    fm1_irq_on();
    return claimed;
}
#endif

static __attribute__((noinline,minsize)) void fx_put(const uint8_t *image, uint8_t *values, unsigned field, unsigned value)
{
    if (image[6]>=4) {
        values+=fx_parameter_offset(image);
        const uint8_t *d=fx_param(image,field);
        unsigned shift=d[20]%8, mask=((1u<<fx_width(d+20))-1u)<<shift;
        unsigned data=value<<shift;
        uint8_t *byte=values+fx_bit(d+20)/8;
        do {
            *byte=(*byte & ~mask) | (data & mask);
            ++byte;
            mask>>=8;
            data>>=8;
        } while (mask);
    } else if (image[6] >= 2) {
        values[field*2] = value;
        values[field*2+1] = value >> 8;
    } else values[field] = value;
#if COMPUTE_ADAPTIVE
    fx_controls_written();
#endif
}

// Only these three published schemas stored a private sync or pedal selector.
static unsigned fx_migrate_clock(unsigned id,unsigned field,unsigned value)
{
    if (id==0x44444c59 && field==4) {
        static const uint8_t digital[]={0,3,4,16,10};
        return value<sizeof digital ? digital[value] : 0;
    }
    if (id==0x4e45424c) {
        if (field==12) return !!value;
        if (field==21 && value && value<=15) return 2+(value-1)/3+6*((value-1)%3);
    }
    if (id==0x474c4954) {
        if (field==1) return !!value;
    }
    return value;
}

static void fx_migrate_glitch_grid(const uint8_t *image,uint8_t *value,unsigned old_frame)
{
    if (fx_u32(image+12)!=0x474c4954 || image[33]!=3 || image[6]<4 || image[32]<5 ||
        !fx_packed_get(image,value,2) || old_frame>=24) return;
    static const uint8_t division[]={12,6,12,18,6,12,18,6,11,18,5,10,17,4,9,16,3,8,15,2,7,14,1,13};
    fx_put(image,value,2,division[old_frame]);
    if (old_frame<5 || old_frame==6)
        fx_put(image,value,4,old_frame==6 ? 29 : 24+old_frame);
}

static int fx_label(const uint8_t *p, unsigned n)
{
    if (!*p) return 0;
    for (unsigned i = 0; i < n; ++i) {
        if (!p[i]) return 1;
        if (p[i] < 32 || p[i] > 126) return 0;
    }
    return 0;
}

static uint32_t fx_crc_update(uint32_t crc,const uint8_t *p,unsigned n)
{
#if COMPUTE_LIB6
    // Reflected CRC32. Expand each row at compile time in XIP. The
    // low and high nibble contributions combine linearly, even for
    // unaligned fragments and incremental NOR reads.
#define CRC_ROW(x) \
    (x)^0x00000000u,(x)^0x77073096u,(x)^0xee0e612cu,(x)^0x990951bau, \
    (x)^0x076dc419u,(x)^0x706af48fu,(x)^0xe963a535u,(x)^0x9e6495a3u, \
    (x)^0x0edb8832u,(x)^0x79dcb8a4u,(x)^0xe0d5e91eu,(x)^0x97d2d988u, \
    (x)^0x09b64c2bu,(x)^0x7eb17cbdu,(x)^0xe7b82d07u,(x)^0x90bf1d91u
    static const uint32_t table[256]={
        CRC_ROW(0x00000000u),CRC_ROW(0x1db71064u),CRC_ROW(0x3b6e20c8u),CRC_ROW(0x26d930acu),
        CRC_ROW(0x76dc4190u),CRC_ROW(0x6b6b51f4u),CRC_ROW(0x4db26158u),CRC_ROW(0x5005713cu),
        CRC_ROW(0xedb88320u),CRC_ROW(0xf00f9344u),CRC_ROW(0xd6d6a3e8u),CRC_ROW(0xcb61b38cu),
        CRC_ROW(0x9b64c2b0u),CRC_ROW(0x86d3d2d4u),CRC_ROW(0xa00ae278u),CRC_ROW(0xbdbdf21cu),
    };
#undef CRC_ROW
    while (n--) crc=(crc>>8)^table[(crc^*p++)&255];
#else
    for (unsigned i = 0; i < n; ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((0u - (crc & 1)) & 0xedb88320u);
    }
#endif
    return crc;
}

static uint32_t fx_crc32(const uint8_t *p,unsigned n)
{
    return ~fx_crc_update(~0u,p,n);
}

static int fx_crc_ok(const uint8_t *p,unsigned n)
{
    return fx_crc32(p,n-4)==fx_u32(p+n-4);
}

static unsigned micro_width(const uint8_t *p)
{
    return fx_snapshot_bytes(p);
}

static unsigned micro_value(const uint8_t *p,const uint8_t *snapshot,unsigned field)
{
    return p[6]>=4 ? fx_packed_get(p,snapshot,field) :
           p[6]==1 ? snapshot[field] : fx_u16(snapshot+2*field);
}

static const uint8_t *micro_factory(const uint8_t *image)
{
    if ((image[4]&31)!=2) return NULL;
    unsigned n=fx_u32(image+8);
    return image+n-4-fx_u16(image+n-6);
}

#if COMPUTE_M7
static void fx_copy_factory(FxInstance *inst)
{
    unsigned selector=fx_seq_ref(inst,0);
    if (!selector) return;
    unsigned pattern=fx_get(inst,selector-1);
    if (pattern>=4) return;
    const int8_t *row=(const int8_t *)(fx_payload(inst->image)+fx_u16(inst->image+28))+16*pattern;
    for (unsigned i=0;i<16;++i) fx_put(inst->image,inst->value,fx_seq_ref(inst,4+i)-1,24+row[i]);
    fx_put(inst->image,inst->value,selector-1,4);
}

static void ps_unpack_factory(FxInstance *inst)
{
    if (fx_pitsch(inst)) fx_copy_factory(inst);
}
#endif

// SPL2 has two capture banks and D+1 replies, all 16-byte aligned.
// Bit 7 omits PCM for control-only jobs. Lengths are in 16-byte units.
#if COMPUTE_M7
static unsigned split_stride(const uint8_t *p,const uint8_t *d)
{
    return 16u*(d[12]&127) + (d[12]&128 ? 0 : 8u*p[60]);
}
static unsigned split_history(const uint8_t *d) { return (fx_u32(d+4)+15)&~15u; }
static unsigned split_lease(const uint8_t *p,const uint8_t *d)
{
    return split_history(d)+2*split_stride(p,d)+(p[61]+1)*16u*d[15];
}
#endif

static __attribute__((minsize)) unsigned fx_validate(const uint8_t *p, unsigned n)
{
    if (n < FX_HEADER + 4 || n > FX_CAPACITY || memcmp(p, "LLFX", 4) ||
        fx_u32(p+8) != n) return FX_FORMAT;
    if (!fx_crc_ok(p,n)) return FX_CRC;
    unsigned container=p[4]&31u;
    if (fx_service_shift(p) && (p[6]!=6 || !fx_wide(p))) return FX_ABI;
    if (fx_wide(p) && (!COMPUTE_M7 || p[6]<4 || fx_nam(p))) return FX_ABI;
    if ((p[4]&128) && (!COMPUTE_M7 || p[6]<4)) return FX_ABI;
    if ((container != 1 && !(COMPUTE_M7 && container==2)) || p[5] != 1 ||
#if COMPUTE_ADAPTIVE
        (p[6] != 1 && p[6] != 2
#if COMPUTE_M7
         && p[6] != 3 && p[6] != 4 && p[6] != 5
#if COMPUTE_LIB6
         && p[6]!=6
#endif
#endif
        ) ||
#else
        p[6] > 1 ||
#endif
        p[7] != 1 || fx_u32(p+20) != 48000 ||
        fx_u16(p+24) != EFFECT_FRAMES || (p[33] != 1 && !(COMPUTE_M7 && (p[33]==2 || p[33]==3 || (fx_nam(p) && p[6]>=4 && !p[35] && fx_u16(p+36)==8 && !fx_u32(p+60)) || (fx_sequence(p) && p[6]>=4 && !p[35] && !fx_u32(p+60))))) || ((p[34]&0x61)!=1 || (!COMPUTE_M7 && (p[34]&128)) || ((p[34]>>1)&15)>(p[6]>=5 ? 12 : 0)) ||
#if COMPUTE_WET
#if COMPUTE_M7
        ((p[6]==3 || (p[6]>=4 && fx_phased(p))) ? ((p[6]==3 && p[35]!=2) || fx_u16(p+36) || (p[60]!=32 && p[60]!=64 && p[60]!=128) ||
                     p[61]<2 || p[61]>8 || fx_u16(p+62)!=16) :
#endif
        (p[35] == 1 ? ((p[6] != 2 && p[6] < 4) || (p[60] != 32 && p[60] != 64 && p[60] != 128) ||
                        p[61] != 2 || !fx_u16(p+62)) : (p[35] || fx_u16(p+60)))
#if COMPUTE_M7
        )
#endif
        ||
#else
        p[35] || fx_u32(p+60) ||
#endif
        (p[6] < 2 && fx_u16(p+38))) return FX_ABI;
    unsigned code = fx_u16(p+28), entry = fx_u16(p+30);
    unsigned extra=fx_sequence(p) ? 64 : 0, end=FX_HEADER+p[32]*FX_PARAM_SIZE;
    if (p[6]>=4) {
        end=68+24*p[32];
        if (end>n-4 || fx_u32(p+64)>n-4-end || p[32]>8*fx_snapshot_bytes(p)) return FX_BOUNDS;
        end+=fx_u32(p+64);
        unsigned aligned=(end+15u)&~15u;
        if (aligned>n-4) return FX_BOUNDS;
        while (end<aligned) if (p[end++]) return FX_FORMAT;
    } else if (p[32]>FX_LEGACY_PARAMS) return FX_BOUNDS;
#if COMPUTE_M7
    if (fx_phased(p)) {
        if (end+16+4>n) return FX_BOUNDS;
        const uint8_t *d=p+end;
        unsigned tail=fx_u16(d+10);
        if (memcmp(d,fx_exchange(p) ? "SPL2" : "SPL1",4) || !fx_u32(d+4) || fx_u32(d+4)>FX_STATE ||
            (code&3) || (fx_u16(d+8)&3) || (tail&1) || tail>=code || tail==entry ||
            d[13]>=p[32] || !d[14] || d[14]>8) return FX_BOUNDS;
        FxControl enable=fx_control(p,d[13]);
        if (fx_exchange(p)) {
            if (!d[15] || enable.min || !enable.max || enable.max>255 || enable.step!=1 ||
                split_lease(p,d)>FX_STATE) return FX_FORMAT;
        } else {
            if (d[12]>=p[32] || d[12]==d[13] || d[15]!=1) return FX_BOUNDS;
            if (enable.min || enable.max!=1 || enable.step!=1 || enable.initial ||
                fx_control(p,d[12]).max>31) return FX_FORMAT;
        }
        extra=16+fx_u16(d+8);
    }
#endif
    unsigned bank_bytes=container==2 ? fx_u16(p+n-6) : 0;
    if (container==2 && bank_bytes<10) return FX_FORMAT;
    if (fx_state_bytes(p) > FX_STATE || (entry & 1) || (code & 1) ||
        entry >= code || end + extra + code + bank_bytes + 4 != n) return FX_BOUNDS;
#if COMPUTE_M7
    if (fx_dynamic_latency(p) && (entry<16 || fx_nam(p))) return FX_ABI;
#endif
    if (fx_sequence(p)) {
        const int8_t *patterns=(const int8_t *)(p+end+code);
        for (unsigned i=0;i<64;++i) if (patterns[i]<-24 || patterns[i]>24) return FX_FORMAT;
    }
    if (!fx_u32(p+12) || !fx_u32(p+16) || !fx_label(p+40, 20)) return FX_FORMAT;
    unsigned bits=0, labels=0, levels=0, native=0, tails=0, duck=0;
    int paired=p[6]>=5 && p[32] && fx_control(p,p[32]-1).unit==LLFX_UNIT_SYNC_ENABLE;
    for (unsigned i = 0; i < p[32]; ++i) {
        const uint8_t *v = fx_param(p, i);
        FxControl c = fx_control(p, i);
        if (!fx_label(v, (p[6]==2 || p[6]==3) ? 8 : 12) || c.unit > LLFX_UNIT_SYNC_ENABLE || c.min > c.initial ||
            c.initial > c.max || !c.step || (c.max-c.min) % c.step || (c.initial-c.min) % c.step) return FX_FORMAT;
        if (c.unit==LLFX_UNIT_SYNC_ENABLE) {
            if (!paired || i+1!=p[32] || p[33]!=3 || !(native&1) || c.min || c.max!=1 ||
                c.step!=1 || fx_u16(v+22)) return FX_FORMAT;
        } else if (c.unit==LLFX_UNIT_DUCK) {
            if (!FX_WET_ENVELOPE || p[6]<4 || p[35]!=1) return FX_ABI;
            if (duck || c.min || c.max!=100 || c.initial || c.step!=1 || fx_u16(v+22)) return FX_FORMAT;
            duck=1;
        } else if (c.unit>=LLFX_UNIT_HZ_TABLE) {
            if (tails || p[33]<3 || p[6]<4 || !fx_u16(v+22)) return FX_FORMAT;
        } else if (c.unit>=LLFX_UNIT_SYNC) {
            unsigned mask=1u<<(c.unit-LLFX_UNIT_SYNC);
            if (p[33]<3 || (native & mask) || c.min!=(unsigned)((fx_sequence(p) || paired) && c.unit==LLFX_UNIT_SYNC) || (c.max!=(c.unit==LLFX_UNIT_SYNC ? 18u : 1u) && !(c.unit==LLFX_UNIT_RETRIG && c.max==2)) ||
                c.step!=1 || (p[6]>=4 && fx_u16(v+22))) return FX_FORMAT;
            native|=mask;
        } else if (tails) {
#if COMPUTE_M7
            if (i+2+paired<p[32] || !fx_foot_fields(p)) return FX_FORMAT;
#else
            return FX_FORMAT;
#endif
        } else if (c.unit==LLFX_UNIT_PITCH_ST) {
            if (c.min || c.max!=100 || c.step!=1) return FX_FORMAT;
        } else if (c.unit==LLFX_UNIT_TAILS) {
            if (!COMPUTE_WET || p[35]>1 || !fx_u16(p+62) ||
                c.min || c.max!=1 || c.step!=1) return FX_FORMAT;
            tails=1;
        } else if (c.unit>=LLFX_UNIT_DRY) {
            unsigned flag=1u<<(c.unit-LLFX_UNIT_DRY);
            if ((levels & flag) || c.min || c.max!=LLFX_LEVEL_MAX || c.step!=1) return FX_FORMAT;
            levels |= flag;
        }
        if (p[6]>=4) {
            unsigned width=fx_width(v+20), offset=fx_u16(v+22);
            if (!width || width>16 || fx_bit(v+20)!=bits || bits+width>8*fx_snapshot_bytes(p) || c.max >= (1u<<width)) return FX_FORMAT;
            bits+=width;
            if (offset) {
                unsigned count=1+(c.max-c.min)/c.step;
                unsigned numeric=c.unit>=LLFX_UNIT_HZ_TABLE;
                if (count>255) return FX_FORMAT;
                int compact=p[6]>=5 && (offset&0x8000);
                if (compact && numeric) return FX_FORMAT;
                if ((compact ? offset&32767 : offset)!=labels+1) {
                    // Only a whole, previously validated table may be reused.
                    unsigned j=0;
                    for (;j<i;++j) {
                        if (fx_u16(fx_param(p,j)+22)!=offset) continue;
                        FxControl prior=fx_control(p,j);
                        if ((prior.unit>=LLFX_UNIT_HZ_TABLE)==numeric &&
                            1u+(prior.max-prior.min)/prior.step==count) break;
                    }
                    if (j==i) return FX_FORMAT;
                    continue;
                }
                if (compact) {
                    unsigned span=fx_scale_validate(fx_param(p,p[32])+labels,fx_u32(p+64)-labels,count);
                    if (!span) return FX_FORMAT;
                    labels+=span;
                    continue;
                }
                if (labels+(numeric ? 2 : 12)*count>fx_u32(p+64)) return FX_FORMAT;
                if (c.unit>=LLFX_UNIT_HZ_TABLE) labels+=2*count;
                else for (unsigned j=0;j<count;++j,labels+=12)
                    if (!fx_label(fx_param(p,p[32])+labels,12)) return FX_FORMAT;
            }
        }
    }
    if (p[6]>=4) {
#if COMPUTE_M7
        if (p[4]&FX_METADATA) {
            unsigned rc=fx_metadata_validate(p,labels,fx_u32(p+64)-labels);
            if (rc) return rc;
        } else
#endif
        if (labels!=fx_u32(p+64)) return FX_FORMAT;
    }
    if (!p[35] && fx_u16(p+62) && !tails) return FX_FORMAT;
    if ((p[33]==3 || fx_sequence(p)) && !native) return FX_FORMAT;
    if ((levels || duck) && levels!=3) return FX_FORMAT;
    if (bank_bytes) {
        const uint8_t *b=micro_factory(p);
        unsigned w=micro_width(p);
        if (memcmp(b,"MPR1",4) || b[4]!=1 || !b[5] || b[5]>32 ||
            b[6]!=w || b[7]!=p[32] || bank_bytes!=10+b[5]*(16+w)) return FX_FORMAT;
        for (unsigned j=0;j<b[5];++j) {
            const uint8_t *row=b+8+j*(16+w);
            if (!fx_label(row,16)) return FX_FORMAT;
            for (unsigned i=0;i<p[32];++i) {
                unsigned v=micro_value(p,row+16,i);
                FxControl c=fx_control(p,i);
                if (v<c.min || v>c.max || (v-c.min)%c.step) return FX_FORMAT;
            }
        }
    }
    return FX_OK;
}

#if COMPUTE_ADAPTIVE
// Only user controls and tempo determine this epoch. Host pointers and
// transient button/attack bytes must never invalidate a measured budget.
static __attribute__((noinline,minsize)) uint32_t fx_budget_key(const FxInstance *inst)
{
    uint32_t key=2166136261u;
    const uint8_t *values=inst->value+fx_parameter_offset(inst->image);
    unsigned bytes=inst->image[6]>=4 ? fx_snapshot_bytes(inst->image) :
        inst->image[32]*(inst->image[6]>=2 ? 2 : 1);
    unsigned i=0;
    for (;i+4<=bytes;i+=4) {
        uint32_t word;
        __builtin_memcpy(&word,values+i,4);
        key=(key^word)*16777619u;
    }
    for (;i<bytes;++i) key=(key^values[i])*16777619u;
#if COMPUTE_M7
    key=(key^master_bpm)*16777619u;
#endif
    return key;
}

static void fx_budget_observe(FxInstance *inst,unsigned frames,unsigned ticks,uint32_t key)
{
#if COMPUTE_M7
    if (clock_domain==396) ticks=(ticks*11+9)/10;
#endif
    if (key!=inst->budget_key || frames!=inst->budget_block) {
        if (inst->budget_block && key!=inst->budget_key) budget_changed|=1;
        inst->budget_key=key;
        inst->budget_block=frames;
        inst->budget_frames=inst->budget_peak=inst->budget_previous=0;
    }
    // A changed slice size starts a new measurement in its own units.
    if (ticks>inst->budget_peak) inst->budget_peak=ticks;
    inst->budget_frames+=frames;
    if (inst->budget_frames>=96000) {
        inst->budget_previous=inst->budget_peak;
        inst->budget_peak=0;
        inst->budget_frames=48000;
    }
}

// One second of actual rendering is required. Retain two windows of peaks,
// including control transitions. Scheduling and headroom are charged
// once per route, outside the measured process calls.
static unsigned fx_budget_cost(const FxInstance *inst,unsigned frames)
{
    unsigned slice=frames>EFFECT_FRAMES ? EFFECT_FRAMES : frames;
    if (inst->budget_frames<48000 || inst->budget_block!=slice) return 0;
    unsigned peak=inst->budget_peak>inst->budget_previous ? inst->budget_peak : inst->budget_previous;
    return peak*(frames/slice);
}
#endif

#if COMPUTE_M7
#include "midi_router.h"
#endif
#if COMPUTE_WET
enum { FX_WORKER_PORT_BYTES=
#if COMPUTE_M7
    LLFX_AUX_PORT_BYTES+32
#else
    LLFX_PROCESS_BYTES
#endif
 };
static unsigned fx_worker_port_bytes(const uint8_t *image)
{
    return COMPUTE_M7 && fx_wide(image) ? LLFX_SNAPSHOT32_PATTERNS+fx_service_shift(image) : LLFX_PROCESS_BYTES;
}
#if FX_HARDWARE_FFT
#include "wet_fft.h"
#endif
#if COMPUTE_M7
#include "split_lane.h"
#include "nam_lane.h"

// Update on publication, rollback or a live latency change, never per sample.
// The shared prefix feeds both branches. A merged stream has one reference
// time: the later branch (including NAM when its peer is delayed by align8).
static __attribute__((noinline)) void fx_alignment(EffectRoute *r)
{
    if (!r->align8 && !r->raw_input) return;
    unsigned end=r->count-r->post, delay=0, prefix=0, left=0;
    r->align_suspended=0;
    for (unsigned i=0;i<r->count;++i) {
        FxInstance *inst=r->active[i].state;
        if (i==r->pre) prefix=delay;
        if (i==r->split) { left=delay; delay=prefix; }
        if (i==end && left>delay) delay=left;
        if (r->align8 && i>=r->pre && i<end && inst->dynamic_latency && inst->latency_frames)
            r->align_suspended=1;
        if (r->raw_input) {
            if (!fx_parameter_offset(inst->image) && fx_raw_input_requested(inst->image)) {
                uint16_t frames=delay;
                memcpy(inst->value+LLFX_RAW_LATENCY_OFFSET,&frames,sizeof frames);
            }
            delay=inst->latency_frames>UINT16_MAX-delay ? UINT16_MAX : delay+inst->latency_frames;
        }
    }
}

// Keep the ordinary LLFX dispatch in the audio path under -Oz.
static inline __attribute__((always_inline)) void fx_sync_process(FxInstance *inst,int32_t *pcm,unsigned frames)
{
    if (!inst->dynamic_latency) {
        inst->process(inst->state,inst->value,pcm,frames);
        return;
    }
    uint32_t latency=inst->process_latency(inst->state,inst->value,pcm,frames);
    if (latency!=LLFX_LATENCY_UNCHANGED && latency!=inst->latency_frames) {
        inst->latency_frames=latency;
        fx_alignment(&guitar_route);
    }
}
#endif
#include "wet_lane.h"
#endif
static void fx_process(void *opaque, int32_t *stereo, unsigned frames)
{
    FxInstance *inst = opaque;
#if COMPUTE_M7
    if (inst->image[33]>=3) {
        if (nam_effect(inst)) { nam_process(inst,stereo,frames); return; }
        fx_clock_snapshot(inst);
        inst->value[LLFX_INPUT_ATTACK]=input_onset ? input_onset : 255;
    }
#endif
#if COMPUTE_WET
#if COMPUTE_M7
    // Profile and worker mode were validated before publication. Keep the
    // synchronous case on one path without any routing checks per slot.
    if (inst->image[35]) {
        if (wet_enabled(inst)) wet_insert(inst,stereo,frames);
        else split_process(inst,stereo,frames);
        return;
    }
#else
    if (wet_enabled(inst)) { wet_insert(inst, stereo, frames); return; }
#endif
    // A muted DMA trial can publish a route before its tail transition commits.
    // The ringing instance is already being rendered once by sync_tail_finish.
    if (sync_tails.ringing && (sync_tails.ringing & (1u<<(inst-fx_instances)))) return;
#endif
#if COMPUTE_ADAPTIVE
    uint32_t key=inst->budget_key;
    if (!inst->budget_block || inst->budget_epoch!=control_epoch) {
        key=fx_budget_key(inst);
        inst->budget_epoch=control_epoch;
    }
    uint32_t begin=fm1_ticks();
#endif
#if COMPUTE_M7
    fx_sync_process(inst,stereo,frames);
#else
    inst->process(inst->state, inst->value, stereo, frames);
#endif
#if COMPUTE_ADAPTIVE
    unsigned spent=fm1_ticks()-begin;
    fx_budget_observe(inst,frames,spent,key);
#if COMPUTE_PROBE
    if (hl_state==HL_RUN && !admission_frame) {
        for (unsigned k=0;k<4;k++) if (fx_live.slot[k]==inst) {
            unsigned *p=probe_slots[k];
            ++p[0]; p[1]+=spent;
            if (spent>p[2]) p[2]=spent;
            break;
        }
    }
#endif
#endif
#if COMPUTE_WET
    inst->value[FX_CONTROL_BYTES]=0; // synchronous discontinuity consumed
#endif
}

#if COMPUTE_M7
static uint8_t *fx_raw_input_port(const uint8_t *image,uint8_t *params)
{
    return params+(fx_wide(image) ? LLFX_SNAPSHOT32_RAW+fx_service_shift(image) : LLFX_RAW_INPUT_OFFSET);
}

static void fx_process_raw(void *opaque,int32_t *stereo,unsigned frames)
{
    FxInstance *inst=opaque;
    uint8_t *port=fx_raw_input_port(inst->image,inst->value);
    __builtin_memcpy(port,&raw_input_slice,sizeof raw_input_slice);
    fx_process(inst,stereo,frames);
    // Detached synchronous tails may run later with a zero-input block.
    __builtin_memset(port,0,sizeof raw_input_slice);
}
static unsigned fx_aux_routes(void)
{
    // One selector per physical port, resolved once at the slice boundary.
    unsigned flags=0;
    for (unsigned j=0;j<2;++j) {
        FxInstance *inst=guitar_route.aux[j];
        if (!inst) continue;
        const uint8_t *d=fx_resources(inst->image)+1+3*j;
        if (fx_meta_condition(inst,d[0],1,fx_u16(d+1))) flags|=1u<<j;
    }
    return flags;
}
static void fx_process_midi(void *opaque,int32_t *stereo,unsigned frames)
{
    FxInstance *inst=opaque;
    if (wet_enabled(inst) || split_effect(inst)) {fx_process(inst,stereo,frames); return;}
    midi_job_begin(&midi_sync_job,inst,clock_frame,frames,inst->value);
    if (fx_raw_input_requested(inst->image)) fx_process_raw(inst,stereo,frames);
    else fx_process(inst,stereo,frames);
    midi_job_end(&midi_sync_job,inst);
    midi_port_set(inst->value+fx_service_shift(inst->image),NULL);
}
static void fx_process_aux(void *opaque,int32_t *stereo,unsigned frames)
{
    FxInstance *inst=opaque;
    LlfxAuxAudio port={
        guitar_route.aux[0]==inst ? aux_slice.send : NULL,
        guitar_route.aux[1]==inst ? aux_slice.input : NULL,
        guitar_route.aux[0]==inst && aux_slice.send_valid, clock_frame
    };
    llfx_aux_set(inst->value+fx_service_shift(inst->image),&port);
    if (inst->midi_flags) fx_process_midi(inst,stereo,frames);
    else if (fx_raw_input_requested(inst->image)) fx_process_raw(inst,stereo,frames);
    else fx_process(inst,stereo,frames);
    llfx_aux_set(inst->value+fx_service_shift(inst->image),NULL);
}
#endif

enum { DMA_EDIT, DMA_HOLD, DMA_TOGGLE, DMA_TOPOLOGY, DMA_PRESSURE, DMA_SERVICES, DMA_RECHECK, DMA_RECOVER };
// Foreground provenance only. MIDI CC also uses DMA_TOGGLE.
enum { DMA_USER_ENABLE=8 };
#if COMPUTE_ADAPTIVE
static unsigned fx_publish_route(const FxSetup *next,int transition);
static unsigned fx_publish(const FxSetup *next);
#include "adaptive_dma.h"
#endif

#if COMPUTE_M7
static __attribute__((noinline,minsize)) uint8_t *fx_find_room(const FxSetup *next, unsigned size, int state, int high);
static int split_reclaim_ir(const FxSetup *next);
#endif

#if COMPUTE_M7
static void fx_process_narrow(void *opaque,int32_t *pcm,unsigned frames)
{
    FxInstance *inst=opaque;
    for (unsigned i=0;i<2*frames;++i) pcm[i]=audio_clip24(pcm[i]);
    if (guitar_route.aux[0]==inst || guitar_route.aux[1]==inst) fx_process_aux(inst,pcm,frames);
    else if (inst->midi_flags) fx_process_midi(inst,pcm,frames);
    else if (fx_raw_input_requested(inst->image)) fx_process_raw(inst,pcm,frames);
    else fx_process(inst,pcm,frames);
}
#endif
static __attribute__((noinline,minsize)) unsigned fx_apply_route(const FxSetup *next, int transition)
{
#if COMPUTE_WET
#if COMPUTE_M7
    if (!midi_room(next)) {adaptive_notice("MIDI voices full"); return FX_MODE;}
    FxInstance *owners[2]={0};
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=next->slot[i];
        if (!inst) continue;
        const uint8_t *d=fx_resources(inst->image);
        if (!d) continue;
        if (d[0]) {
            unsigned copies=0;
            for (unsigned k=0;k<FX_SLOTS;++k)
                copies+=next->slot[k] && fx_u32(next->slot[k]->image+12)==fx_u32(inst->image+12);
            if (copies>d[0]) return FX_INSTANCE_LIMIT;
        }
        if (!(next->enabled & (1u<<i))) continue;
        for (unsigned j=0;j<2;++j) if (fx_u16(d+2+3*j)) {
            if (owners[j]) return FX_AUX_BUSY;
            owners[j]=inst;
        }
    }
    unsigned split_count=0, resident=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        if (!split_effect(next->slot[i]) || fx_exchange(next->slot[i]->image)) continue;
        resident|=split_residency(next->slot[i]);
        if (next->enabled & (1u<<i)) ++split_count;
    }
    if (split_count>1) { adaptive_notice("CAB lane occupied"); return FX_MODE; }
#endif
    unsigned count = 0;
    FxInstance *requested = wet_requested(next);
    for (unsigned i = 0; i < FX_SLOTS; ++i)
        count += !!((next->enabled & (1u << i)) && wet_enabled(next->slot[i]));
    FxInstance *tail=wet_retained(next);
    if (requested && (!worker_online() || count > 1 || (tail && tail!=requested && fx_tails_on(tail)))) {
        adaptive_notice(worker_online() ? "Wet lane occupied" : "CPU1 offline");
        return FX_MODE;
    }
#endif
    EffectSlot slots[FX_SLOTS];
#if COMPUTE_M7
    int wide_source=0, split_wide=0;
    unsigned pre=0, branch=0, merge=0;
    int alignment=0, unknown=0;
    if (next->parallel && (next->pre>route_mid(next) || route_mid(next)>route_end(next) ||
        route_end(next)>FX_SLOTS || next->pre==route_end(next) || route_balance(next)>100))
        return FX_PARALLEL;
#endif
    for (unsigned i = 0; i < FX_SLOTS; ++i) {
        slots[i].instance = (EffectInstance){fx_process, next->slot[i]};
        slots[i].enabled = next->slot[i] && (next->enabled & (1u << i));
#if COMPUTE_M7
        if (next->parallel) {
            if (i==next->pre) split_wide=wide_source;
            if (i==route_mid(next)) wide_source=split_wide;
            if (i==route_end(next)) wide_source=1; // Live merge gain may reach 4x.
            pre+=slots[i].enabled && i<next->pre;
            branch+=slots[i].enabled && i<route_mid(next);
            merge+=slots[i].enabled && i<route_end(next);
            if (slots[i].enabled && i>=next->pre && i<route_end(next)) {
                const FxInstance *inst=next->slot[i];
                if (nam_effect(inst)) alignment=i<route_mid(next) ? 1 : -1;
                else if (!inst->dynamic_latency && inst->latency_frames) unknown=1;
            }
        }
        if (slots[i].enabled) {
            if (owners[0]==next->slot[i] || owners[1]==next->slot[i]) slots[i].instance.process=fx_process_aux;
            else if (next->slot[i]->midi_flags) slots[i].instance.process=fx_process_midi;
            else if (fx_raw_input_requested(next->slot[i]->image)) slots[i].instance.process=fx_process_raw;
            int wide=next->slot[i]->image[34]&128;
            if (wide_source && !wide) slots[i].instance.process=fx_process_narrow;
            wide_source=wide || wet_enabled(next->slot[i]);
        }
#endif
    }
#if COMPUTE_M7
    int split=next->parallel;
#else
    if (next->parallel)
        for (unsigned i = 2; i < FX_SLOTS; ++i)
            if (next->slot[i]) return FX_PARALLEL;
    int split = next->parallel && next->slot[0] && next->slot[1];
#endif
    EffectRoute route;
#if COMPUTE_M7
    unsigned bank=fx_route_bank^1;
    EffectBranch branches[2]={{slots,FX_SLOTS,EFFECT_UNITY},{0}};
    if (!effect_route_prepare(&route,branches,fx_routes.active[bank],sizeof fx_routes.active[bank])) return FX_BOUNDS;
#else
    unsigned mid=split ? 1 : FX_SLOTS;
    EffectBranch branches[2] = {{slots, mid, split ? EFFECT_UNITY/2 : EFFECT_UNITY},
                                {slots + mid, FX_SLOTS-mid, split ? EFFECT_UNITY/2 : 0}};
    FxRouteStorage *storage = &fx_routes[fx_route_bank ^ 1];
    if (!effect_route_prepare(&route, branches, storage, sizeof *storage)) return FX_BOUNDS;
#endif
#if COMPUTE_ADAPTIVE
#if COMPUTE_M7
    if (split) {
        route.scratch=fx_routes.scratch;
        route.gain[0]=route.gain[1]=EFFECT_UNITY/2;
        route.split=branch;
        if (alignment && !unknown) {
            route.align8=fx_routes.history[bank];
            route.delay_b=alignment>0;
            memset(route.align8,0,sizeof fx_routes.history[bank]);
        }
        route.pre=pre;
        route.post=route.count-merge;
        route.mode=next->mode ? next->mode : ROUTE_STEREO;
        route.target=route_gains(next);
        route.position=route.target;
    }
    route.aux[0]=owners[0]; route.aux[1]=owners[1];
    for (unsigned i=0;i<route.count;++i) {
        FxInstance *inst=route.active[i].state;
        if (inst->retrig_field || inst->peak_request) route.attack_listeners |= 1u<<i;
        route.raw_input |= fx_raw_input_requested(inst->image);
    }
#if FX_WET_ENVELOPE
    // DUCK consumes the live instrument slice in the CPU0 mixer only.
    if (requested && wet_change(next).duck_bit) route.raw_input=1;
#endif
    // The full candidate graph is known. Reserve one shared workspace for
    // all CAB instances, including bypassed ones, before publishing it.
    int claim=resident && (!spl.ir || ((resident&SPL_FULL_IR) && !spl.buffers));
    uint8_t *previous_ir=spl.ir;
    int full=claim;
    if (claim) {
        uint8_t *room=fx_find_room(next,sizeof(SplitBuffers),1,1);
        if (!room) room=fx_find_room(next,sizeof(SplitBuffers),0,1);
        if (!room && !(resident&SPL_FULL_IR) && nam_requested(next)) {
            full=0;
            room=fx_find_room(next,LIR_HEAD_MAX,1,1);
            if (!room) room=fx_find_room(next,LIR_HEAD_MAX,0,1);
        }
        if (!room) return FX_STATE_RAM;
        if (full) spl.buffers=(SplitBuffers *)room;
        if (!spl.ir) spl.ir=full ? spl.buffers->ir : room;
    }
#endif
    unsigned status = commit_latency(next, &route, fixed_mode, dsp_limit, transition);
    if (status) {
#if COMPUTE_M7
        if (claim) {
            if (full) spl.buffers=0;
            spl.ir=previous_ir;
        }
#endif
        return status;
    }
    fx_route_bank ^= 1;
#else
    (void)transition;
    fm1_irq_off();
    if (route.count && (next->enabled & ~fx_live.enabled ||
#if COMPUTE_M6
                        // Dropping a slot during removal only reduces the workload.
                        (next->slot[0] && next->slot[0] != fx_live.slot[0]) ||
                        (next->slot[1] && next->slot[1] != fx_live.slot[1])
#else
                        next->slot[0] != fx_live.slot[0] || next->slot[1] != fx_live.slot[1]
#endif
                        ) && !m3_admit(m3_load() | LOAD_EFFECTS)) {
        fm1_irq_on();
        return FX_MODE;
    }
    guitar_route = route;
    fx_live = *next;
    fx_route_bank ^= 1;
    fm1_irq_on();
#endif
    return FX_OK;
}

#if FM1_CPU1_RECORD
static void nam_trace_attempt(const uint8_t *image, const FxInstance *inst)
{
    nam_image_bytes=fx_u32(image+8);
    nam_image_crc=fx_u32(image+nam_image_bytes-4);
    nam_state_size=fx_state_bytes(image);
    nam_entry_addr=inst ? (uintptr_t)inst->process : 0;
    nam_state_addr=inst ? (uintptr_t)inst->state : 0;
    nam_model_index=inst ? inst->value[0] : 0;
    fm1_irq_off();
    cpu1_before=cpu1_snapshot();
    fm1_irq_on();
}
#endif

static unsigned fx_publish_route(const FxSetup *next, int transition)
{
#if FM1_CPU1_RECORD
    FxInstance *nam=nam_requested(next);
    if (nam) nam_trace_attempt(nam->image,nam);
#endif
#if DMA_EVIDENCE
    unsigned serial=dma_serial;
#endif
    unsigned rc=fx_apply_route(next,transition);
#if DMA_EVIDENCE
    // Lane ownership and workspace checks can reject the edit before
    // plan_graph_for. Keep these separate from a measured DMA failure.
    if (rc && serial==dma_serial && rc!=FX_PARALLEL && rc!=FX_BOUNDS) {
        GraphKey key=graph_key(next,requested_services());
        DmaEvent event={0};
        for (unsigned j=0;j<5;++j) event.row[j].reason=EV_RESOURCE;
        dma_record(&event,&key,transition==DMA_USER_ENABLE ? DMA_TOGGLE : transition,
                   active_mode,0,-1,0,0,PROBE_RESOURCES,0,dma_source());
        dma_last()->status=rc;
    }
#endif
#if FM1_CPU1_RECORD
    if (nam) {
        fm1_irq_off();
        cpu1_after=cpu1_snapshot();
        nam_activation=!rc ? "Route accepted" : rc==FX_MODE ? adaptive_reason :
                       rc==FX_PARALLEL ? "Parallel slots" : rc==FX_STATE_RAM ? "No CAB workspace" : "Route bounds";
        fm1_irq_on();
    }
#endif
    return rc;
}

static unsigned fx_publish(const FxSetup *next)
{
    return fx_publish_route(next, 0);
}



// A library edit can retire one or several instances. Preserve all instances
// still present anywhere in the new graph, including bypassed or moved ones.
static __attribute__((noinline,minsize)) unsigned fx_publish_retiring(FxSetup *next, int transition)
{
#if COMPUTE_WET
    uint32_t previous=0, retained=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        if (fx_live.slot[i]) previous |= 1u<<(fx_live.slot[i]-fx_instances);
        if (next->slot[i]) retained |= 1u<<(next->slot[i]-fx_instances);
    }
    next->retire=previous & ~retained;
#endif
    unsigned rc=fx_publish_route(next,transition);
#if COMPUTE_M7
    if (!rc && next->retire) {
        for (unsigned i=0;i<sizeof timings/sizeof *timings;++i)
            if (timings[i].retry_ram) timings[i].retry=0;
    }
#endif
    return rc;
}

static unsigned fx_publish_edit(FxSetup *next)
{
    return fx_publish_retiring(next,DMA_TOPOLOGY);
}

static unsigned fx_publish_loaded(FxSetup *next)
{
#if COMPUTE_M7
    unsigned rc=FX_AUDIO_BUSY;
    if (active_mode<0 || (!master.gain && !master.target) || fade_to_silence())
        rc=fx_publish_edit(next);
    fade_from_silence();
    return rc;
#else
    return fx_publish_edit(next);
#endif
}

// Deduplicate immutable images. The extra code bank and instance are never
// referenced by the old route while a replacement is being prepared.
#if COMPUTE_ADAPTIVE
// First-fit allocation against both the audible and unpublished graphs. No
// pool metadata needs rollback if validation or deadline admission fails.
static FxInstance *fx_reserved(const FxSetup *next, unsigned i)
{
    if (i < FX_SLOTS) return fx_live.slot[i];
    if (i < 2*FX_SLOTS) return next->slot[i-FX_SLOTS];
#if COMPUTE_WET
    if (i==2*FX_SLOTS) return wet.owner;
    if (i==2*FX_SLOTS+1) return wet.inflight ? wet_banks[wet.work].instance : 0;
#if COMPUTE_M7
    if (i==2*FX_SLOTS+2) return spl.job_owner;
    if (i==2*FX_SLOTS+3) return !nam_lane.done && worker_busy() ? nam_lane.job : 0;
#endif
    unsigned bank=i-(2*FX_SLOTS+2+2*COMPUTE_M7);
    return (sync_tails.ringing & (1u<<bank)) ? fx_instances+bank : 0;
#else
    return 0;
#endif
}

static unsigned fx_reserved_count(void)
{
#if COMPUTE_WET
    return 2*FX_SLOTS+2+2*COMPUTE_M7+(sync_tails.ringing ? FX_BANKS : 0);
#else
    return 2*FX_SLOTS;
#endif
}
// Images and ordinary effect states grow from the bottom. Place the
// shared split workspace high to leave a contiguous range for later loads.
// Advance past *all* overlapping leases, including the previous graph and
// an outstanding worker, before trying another aligned address.
static int fx_overlap(uintptr_t pos, unsigned size, const void *ptr, unsigned length)
{
    uintptr_t at=(uintptr_t)ptr;
    return length && pos<at+length && at<pos+size;
}

#if COMPUTE_LIB6
// A verified code image may outlive its graph. Never pin an idle image or
// resurrect its DSP state. All code-arena leases (including high-end SPL
// and admission scratch) invalidate overlapping descriptors before use.
static uint32_t fx_generation[FX_BANKS];
#endif
static uint8_t *fx_lease(uintptr_t pos,unsigned size,int state)
{
#if COMPUTE_LIB6
    if (!state) for (unsigned i=0;i<FX_BANKS;++i) {
        if (!fx_generation[i]) continue;
        const uint8_t *image=fx_instances[i].image;
        if (fx_overlap(pos,size,image,fx_u32(image+8)))
            fx_generation[i]=0;
    }
#else
    (void)size; (void)state;
#endif
    return (uint8_t *)pos;
}

static __attribute__((noinline,minsize)) uint8_t *fx_scan_room(const FxSetup *next, unsigned size, int state, int high, const void *ignore)
{
    uintptr_t base=(uintptr_t)(state ? fx_state_pool : _llfx_banks);
    uintptr_t end=base+(state ? sizeof fx_state_pool : FX_POOL_BYTES);
    if (size>end-base) return 0;
    uintptr_t pos=high ? ((end-size) & ~(uintptr_t)15) : base;
    unsigned count=fx_reserved_count();
    while (pos>=base && pos<=end-size) {
        uintptr_t edge=high ? pos+size : pos;
#if COMPUTE_HWDSP
        if (state && fx_overlap(pos,size,hd_lease_start,hd_lease_size))
            edge=(uintptr_t)hd_lease_start+(high ? 0 : hd_lease_size);
#endif
#if FX_HARDWARE_FFT
        const void *pending=wet_fft_buffer;
        unsigned fft_bytes=sizeof(int32_t)*LLFX_REAL_FFT_WORDS;
        if (state && pending && fx_overlap(pos,size,pending,fft_bytes))
            edge=(uintptr_t)pending+(high ? 0 : fft_bytes);
#endif
        unsigned leases=count;
#if COMPUTE_M7
        leases+=4;
#endif
        for (unsigned i=0;i<leases;++i) {
            const void *ptr;
            unsigned length;
#if COMPUTE_M7
            if (i==count) {
                ptr=spl.buffers;
                length=ptr ? sizeof(SplitBuffers) : 0;
            } else if (i==count+1) {
                ptr=spl.state;
                length=spl.state_size;
            } else if (i==count+2) {
                ptr=spl.ir;
                length=ptr && !split_full_ir() ? LIR_HEAD_MAX : 0;
            } else if (i==count+3) {
                ptr=spl.work;
                length=ptr ? sizeof(SplitWork) : 0;
            } else
#endif
            {
                FxInstance *inst=fx_reserved(next,i);
                if (!inst) continue;
                ptr=state ? inst->state : inst->image;
                length=state ? fx_state_bytes(inst->image) : fx_u32(inst->image+8);
            }
            if (ptr==ignore || !fx_overlap(pos,size,ptr,length)) continue;
            uintptr_t at=(uintptr_t)ptr;
            if (high && at<edge) edge=at;
            if (!high && at+length>edge) edge=at+length;
        }
        if (high) {
            if (edge==pos+size) return (uint8_t *)pos;
            if (edge-base<size) break;
            pos=(edge-size) & ~(uintptr_t)15;
        } else {
            if (edge==pos) return (uint8_t *)pos;
            pos=(edge+15) & ~(uintptr_t)15;
        }
    }
    return 0;
}
static uint8_t *fx_find_room_except(const FxSetup *next,unsigned size,int state,int high,const void *ignore)
{
    uint8_t *room=fx_scan_room(next,size,state,high,ignore);
    return room ? fx_lease((uintptr_t)room,size,state) : NULL;
}

static uint8_t *fx_find_room(const FxSetup *next, unsigned size, int state, int high)
{
    return fx_find_room_except(next,size,state,high,NULL);
}
#if COMPUTE_M7
#include "dma_admission.h"
#endif
static uint8_t *fx_room(const FxSetup *next, unsigned size, int state)
{
    return fx_find_room(next,size,state,0);
}
#endif
#if COMPUTE_ADAPTIVE
enum { PROFILE_AUX=1, PROFILE_RAW=2 };
static unsigned fx_time_call(FxInstance *inst, uint8_t *params, int32_t *signal, unsigned frames, unsigned ports)
{
    (void)ports;
#if COMPUTE_M7
    // Exercise raw-reading modules during admission, with a scratch input
    // independent of the writable profiling signal and the live DMA banks.
    int32_t input[EFFECT_FRAMES*SLOTS];
    int32_t send[2*EFFECT_FRAMES];
    LlfxAuxAudio port={send,input,1,0};
    if (ports) memcpy(input,signal,frames*SLOTS*sizeof *input);
    if (ports&PROFILE_AUX) llfx_aux_set(params+fx_service_shift(inst->image),&port);
    if (ports&PROFILE_RAW) __builtin_memcpy(fx_raw_input_port(inst->image,params),&port.input,sizeof port.input);
#endif
    CpuStamp begin = cpu_stamp();
#if COMPUTE_M7
    // Profiling consumes scratch state. Only live calls publish latency.
    if (inst->dynamic_latency) inst->process_latency(inst->state,params,signal,frames);
    else
#endif
    inst->process(inst->state, params, signal, frames);
    CpuStamp end = cpu_stamp();
#if COMPUTE_M7
    if (ports&PROFILE_AUX) llfx_aux_set(params+fx_service_shift(inst->image),NULL);
#endif
    unsigned span = end.tick - begin.tick, irq = end.interrupts - begin.interrupts;
    return span > irq ? span - irq : 0;
}

// The probe sees factory or migrated controls BEFORE LLP restore. Do not key
// on the destination preset, nor on addresses of transient host ports.
static uint32_t fx_profile_key(const FxInstance *inst)
{
    uint32_t key=fx_budget_key(inst);
#if COMPUTE_M7
    key=(key^clock_domain)*16777619u;
#endif
    return (key^fx_u32(inst->image+12))*16777619u ^ fx_u32(inst->image+16);
}

static __attribute__((noinline,minsize)) int fx_profile_pitch(FxInstance *inst,unsigned ports)
{
    enum { PITCH, HARMONIZER, OCTAVE };
    unsigned id = fx_u32(inst->image + 12);
    int kind;
    if (id == 0x504f4c50) kind = PITCH;
    else if (id == 0x4841524d) kind = HARMONIZER;
    else if (id == 0x504f4354) kind = OCTAVE;
    else return 0;
    int polyharm=kind==HARMONIZER && inst->image[6]>=4 && inst->image[32]==9;
    if (!polyharm && (inst->image[6]!=2 || inst->image[32]!=(kind==HARMONIZER ? 2 : 3))) return 0;
    static const uint16_t harmony_max[]={21,100,8,11,22,500,2,100,100};

    for (unsigned i = 0; i < inst->image[32]; ++i) {
        FxControl c = fx_control(inst->image, i);
        if (c.min || c.max!=(polyharm ? harmony_max[i] : 100) || c.step!=(polyharm && i==5 ? 5 : 1)) return 0;
    }

    // Profile each installed binary once per boot, outside the audio IRQ.
    static struct { uint32_t crc, key, peak[5]; } cache[3];
    unsigned *peak = cache[kind].peak;
    uint32_t key=fx_profile_key(inst);
    if (!peak[0] || cache[kind].crc != inst->crc || cache[kind].key!=key) {
        memset(peak, 0, sizeof cache[kind].peak);
        for (unsigned frames = 8; frames <= EFFECT_FRAMES; frames *= 2) {
            unsigned recent[8] = {0}, block = 0;
            uint8_t params[sizeof inst->value];
            memcpy(params, inst->value, sizeof params);
            memset(inst->state, 0, fx_state_bytes(inst->image));
            unsigned phase = 0;
            for (unsigned at = 0; at < 12288; at += frames, ++block) {
                // Fill the history at unison, then cross the reported SHIFT
                // threshold, run at full upward rate, and slew back down.
                if (polyharm && !(at%2048)) {
                    unsigned section=at/2048;
                    fx_put(inst->image,params,0,section & 1 ? 21 : 0);
                    fx_put(inst->image,params,1,100);
                    fx_put(inst->image,params,2,section<2 ? 0 : 1);
                    fx_put(inst->image,params,4,22);
                    fx_put(inst->image,params,5,150);
                    fx_put(inst->image,params,6,section>=4 ? section-3 : 0);
                    fx_put(inst->image,params,8,100);
                } else if (!polyharm && kind != OCTAVE && !(at % 2048)) {
                    const uint8_t shift[] = {50, 56, 100, 100, 0, 25};
                    fx_put(inst->image, params, 0, shift[at / 2048]);
                    if (kind == PITCH) fx_put(inst->image, params, 2, at >= 8192 ? 55 : 0);
                }
                int32_t signal[EFFECT_FRAMES * SLOTS];
                // Prepare two stereo frames per iteration, outside the timer.
                // Keep the phase and every sample identical at DMA8 and DMA16.
                unsigned step=polyharm ? (at<8192 ? 286 : 56) : 9973;
                for (unsigned i=0;i<frames;i+=2) {
                    phase+=step;
                    signal[2*i]=signal[2*i+1]=((int)(phase&65535)-32768)*64;
                    phase+=step;
                    signal[2*i+2]=signal[2*i+3]=((int)(phase&65535)-32768)*64;
                }
                unsigned ticks = fx_time_call(inst, params, signal, frames, ports);
                unsigned single = frames == 8 ? 0 : 1;
                if (ticks > peak[single]) peak[single] = ticks;
                if (frames == 16) {
                    // All alignments of consecutive 16-frame LLFX calls are
                    // possible inside a larger DMA period.
                    recent[block & 7] = ticks;
                    unsigned sum = ticks;
                    for (unsigned j = 1; j < 8; ++j) {
                        sum += recent[(block-j) & 7];
                        if (j == 1 && sum > peak[2]) peak[2] = sum;
                        if (j == 3 && sum > peak[3]) peak[3] = sum;
                        if (j == 7 && sum > peak[4]) peak[4] = sum;
                    }
                }
#ifdef FX_PROFILE_FEED
                if (!(at % 1024)) FX_PROFILE_FEED();
#endif
            }
        }
        cache[kind].key=key;
        cache[kind].crc = inst->crc;
    }
    inst->ticks8 = peak[0];
    inst->ticks16 = peak[1];
    memcpy(inst->window_ticks, peak + 2, sizeof inst->window_ticks);
    return 1;
}

#if COMPUTE_M7
// CPU0 foreground only. One FIFO for parked recalls and live chain edits.
// Costs are raw TIMER4 ticks, before the 396 MHz normalization below.
typedef struct { uint32_t crc, key; uint16_t t8, t16; } FxHint;
#if COMPUTE_LIB6
enum { HINT_COUNT=60 };
static struct {
    uint32_t scope, written;
    uint8_t sector, pages, dirty, observing;
} hint_log;
#else
enum { HINT_COUNT=8 };
#endif
static FxHint hints[HINT_COUNT];
static unsigned hint_cursor;

static void fx_hint_push(FxHint h)
{
    hints[hint_cursor]=h;
    if (++hint_cursor==HINT_COUNT) hint_cursor=0;
}
#endif

static __attribute__((noinline,minsize)) void fx_profile_sync(FxInstance *fresh)
{
    unsigned ports=0;
#if COMPUTE_M7
    // The port descriptors are immutable across all 1536 generic calls.
    if (fx_resources(fresh->image)) ports|=PROFILE_AUX;
    if (fx_raw_input_requested(fresh->image)) ports|=PROFILE_RAW;
    if (nam_effect(fresh)) {
        // A suffix executes concurrently on CPU1. Run it to advance the
        // model, but charge only the CPU0 prefix at the actual starting
        // split. Larger blocks use two back-to-back quanta per slice.
        uint8_t p[]={fresh->value[0],fresh->value[1],fresh->value[2],0,NAM_DMA8_SPLIT,0,1,12,12,12};
        int32_t pcm[16]={0};
        memset(fresh->state,0,fx_state_bytes(fresh->image));
        for (unsigned large=0;large<2;++large) {
            unsigned peak=0;
            for (unsigned block=0;block<4;++block) {
                p[5]=0;
                unsigned ticks=fx_time_call(fresh,p,pcm,8,ports);
                if (ticks>peak) peak=ticks;
                p[5]=1;
                fx_time_call(fresh,p,pcm,8,ports);
                p[6]=0;
                p[3]^=1;
            }
            peak+=6*FM1_TICKS_PER_US; // mailbox and return copy
            if (large) fresh->ticks16=2*peak;
            else fresh->ticks8=peak;
            p[4]=NAM_LARGE_SPLIT;
        }
        return;
    }
#endif
    if (fx_profile_pitch(fresh,ports)) return;
    const uint8_t *image = fresh->image;
#if COMPUTE_M7
    // Reuse only the cold estimate for identical code, initial controls,
    // tempo and clock. Never cache DSP state, a live measurement,
    // a graph qualification or a decision. Normalization happens below.
    uint32_t key=fx_profile_key(fresh);
    for (unsigned i=0;i<HINT_COUNT;++i) {
        const FxHint *h=hints+i;
        if (h->crc==fresh->crc && h->key==key && h->crc) {
            fresh->hint_hit=1;
            fresh->ticks8=h->t8;
            fresh->ticks16=h->t16;
            return;
        }
    }
#endif
    for (unsigned frames = 8; frames <= EFFECT_FRAMES; frames *= 2) {
        // This prepared instance is unpublished until admission succeeds.
        memset(fresh->state, 0, fx_state_bytes(image));
        uint8_t params[sizeof fresh->value];
        memcpy(params, fresh->value, sizeof params);
        // The host and the safety margin are already in the graph budget.
        // Do not turn a cheap call into a 20 us minimum at DMA8.
        unsigned peak = 0;
        // Use the initial controls and a continuous, pitched input. Exercise
        // delayed analysis windows without charging unrelated parameter extremes.
        for (unsigned at=0;at<8192;at+=frames) {
            int32_t signal[EFFECT_FRAMES * SLOTS];
            // Cold recall races USB enumeration. Generate the same ramp in
            // pairs without shortening the warm-up or any measured window.
            unsigned phase=at*273u;
            for (unsigned i=0;i<frames;i+=2,phase+=546u) {
                signal[2*i]=signal[2*i+1]=((int)(phase&65535)-32768)*64;
                signal[2*i+2]=signal[2*i+3]=((int)((phase+273u)&65535)-32768)*64;
            }
#ifdef FX_PROFILE_FEED
            if (!(at%1024)) FX_PROFILE_FEED();
#endif
            unsigned ticks = fx_time_call(fresh, params, signal, frames, ports);
            if (ticks > modes[DMA48_128].period_ticks) ticks = modes[DMA48_128].period_ticks;
            if (ticks > peak) peak = ticks;
        }
        if (frames == 8) fresh->ticks8 = peak;
        else fresh->ticks16 = peak;
    }
#if COMPUTE_M7
    fx_hint_push((FxHint){fresh->crc,key,fresh->ticks8,fresh->ticks16});
#if COMPUTE_LIB6
    if (hint_log.sector && hint_log.scope && hint_log.dirty<HINT_COUNT) ++hint_log.dirty;
#endif
#endif
}
#endif

#if COMPUTE_M7
static void fx_bind_patterns(FxInstance *fresh)
{
    const uint8_t *image=fresh->image;
    const int8_t *bank=(const int8_t *)(fx_payload(image)+fx_u16(image+28));
    memcpy(fresh->value+(fx_wide(image) ? LLFX_SNAPSHOT32_PATTERNS+fx_service_shift(image) : LLFX_SEQUENCE_PATTERNS),&bank,sizeof bank);
}
#endif

static unsigned fx_assign(FxSetup *next,FxInstance *fresh,unsigned slot,unsigned parallel)
{
    next->slot[slot] = fresh;
    next->enabled |= 1u << slot;
    next->parallel = parallel;
    if (!parallel) {
        next->pre=next->mid=next->end=next->mix_code=0;
#if COMPUTE_M7
        next->mode=next->manual=0;
#endif
    }
    return FX_OK;
}

// Internal hand-off from fx_validate or store_file in the same foreground
// transaction. Never hold this view across writes to the transfer buffer.
typedef struct { const uint8_t *bytes; unsigned resident; } FxCheckedImage;

static __attribute__((minsize)) unsigned fx_stage_image(FxSetup *next, FxCheckedImage checked,
                                                       unsigned slot, unsigned parallel)
{
    if (slot>=FX_SLOTS || parallel>1) return FX_BOUNDS;
    const uint8_t *file=checked.bytes;
    unsigned len=fx_u32(file+8);
#if COMPUTE_ADAPTIVE
#if COMPUTE_WET
    // A rapid foreground edit can arrive before another audio block. Reap
    // completed retired jobs without waiting or submitting any new worker job.
    fm1_irq_off();
    if (wet.cut && wet.inflight && (wet_banks[wet.work].done || (!worker_online() && !worker_busy()))) wet_boundary();
#if COMPUTE_M7
    split_collect();
#endif
    fm1_irq_on();
#endif
    // Reordering an existing delay can keep its history even when a second
    // delay line would not fit. Never bind one mutable instance twice.
    uint32_t ringing=0;
#if COMPUTE_WET
    ringing=sync_tails.ringing;
#endif
    for (unsigned offset=0;offset<FX_SLOTS+COMPUTE_WET || ringing;++offset) {
        FxInstance *current;
        if (offset<FX_SLOTS) current=fx_live.slot[(slot+offset)%FX_SLOTS];
#if COMPUTE_WET
        else if (offset==FX_SLOTS) current=wet_retained(next);
#endif
        else {
            current=fx_instances+__builtin_ctz(ringing);
            ringing &= ringing-1;
        }
        if (!current || (current->image!=file &&
            (fx_u32(current->image+8)!=len || memcmp(current->image,file,len)))) continue;
        unsigned other = 0;
        while (other < FX_SLOTS && (other == slot || next->slot[other] != current)) ++other;
        if (other < FX_SLOTS) continue;
        return fx_assign(next,current,slot,parallel);
    }
#endif
    const uint8_t *image = NULL;
    uint8_t *free_bank = 0;
    FxInstance *fresh = 0;
#if COMPUTE_ADAPTIVE
    unsigned used = 0;
    for (unsigned i = 0; i < fx_reserved_count(); ++i) {
        FxInstance *inst = fx_reserved(next, i);
        if (!inst) continue;
        used |= 1u << (inst - fx_instances);
        if (!image && (inst->image==file ||
            (fx_u32(inst->image+8)==len && !memcmp(inst->image,file,len))))
            image = inst->image;
    }
    for (unsigned i = 0; i < FX_BANKS; ++i)
        if (!(used & (1u << i))) { fresh = fx_instances+i; break; }
    uint8_t *state = fx_room(next, fx_state_bytes(file), 1);
    if (!image) free_bank = fx_room(next, len, 0);
#if COMPUTE_M7
    if (fresh && (!state || (!image && !free_bank)) && split_reclaim_ir(next)) {
        if (!state) state=fx_room(next,fx_state_bytes(file),1);
        if (!image && !free_bank) free_bank=fx_room(next,len,0);
    }
#endif
#if FM1_CPU1_RECORD
    if (fx_nam(file) && (!fresh || !state || (!image && !free_bank))) {
        nam_trace_attempt(file,0);
        cpu1_after=cpu1_before;
        nam_activation=!fresh ? "No free FX instance" : !state ? "No state SRAM" : "No code SRAM";
    }
#endif
    if (!fresh) return FX_INSTANCES;
    if (!state) return FX_STATE_RAM;
    if (!image && !free_bank) return FX_CODE_RAM;
#elif COMPUTE_M6
    for (unsigned i = 0; i < FX_BANKS; ++i)
        if (fx_live.slot[0] != &fx_instances[i] && fx_live.slot[1] != &fx_instances[i])
            fresh = &fx_instances[i];
    for (unsigned s = 0; s < FX_SLOTS; ++s) {
        const FxInstance *live = fx_live.slot[s];
        if (live && fx_u32(live->image+8) == len && !memcmp(live->image, file, len))
            image = live->image;
    }
    // First fit in executable SRAM. Both old images remain live through admission.
    for (unsigned offset = 0; !image && offset + len <= FX_POOL_BYTES;) {
        unsigned advance = offset;
        for (unsigned s = 0; s < FX_SLOTS; ++s) {
            const FxInstance *live = fx_live.slot[s];
            if (!live) continue;
            unsigned start = live->image - _llfx_banks;
            unsigned end = start + fx_u32(live->image+8);
            if (offset < end && start < offset + len && end > advance) advance = end;
        }
        if (advance == offset) { free_bank = _llfx_banks + offset; break; }
        offset = (advance + 15u) & ~15u;
    }
    if (!image && !free_bank) return FX_BOUNDS;
#else
    for (unsigned i = 0; i < FX_BANKS; ++i) {
        uint8_t *bank = _llfx_banks[i];
        int used = 0, occupied = 0;
        for (unsigned s = 0; s < FX_SLOTS; ++s) {
            FxInstance *live = fx_live.slot[s];
            used |= live && live->image == bank;
            occupied |= live == &fx_instances[i];
        }
        if (!occupied) fresh = &fx_instances[i];
        if (!used) free_bank = bank;
        else if (fx_u32(bank+8) == len && !memcmp(bank, file, len)) image = bank;
    }
#endif
    if (!image) {
        // Preserve first-fit packing even when the previous placement
        // is idle. Source and destination may partially overlap.
        if (free_bank!=file) {
#if COMPUTE_LIB6
            if (checked.resident) {
                if (len>MICRO_START) micro_cached=0;
                memcpy(fx_transfer,file,len);
                file=fx_transfer;
            }
#endif
            memcpy(free_bank,file,len);
            FX_CODE_SYNC();
        }
        image = free_bank;
    }
#if COMPUTE_LIB6
    fx_generation[fresh-fx_instances]=0;
#endif
    memset(fresh, 0, sizeof *fresh);
#if COMPUTE_ADAPTIVE
    fresh->state = state;
#endif
    fresh->image = image;
#if COMPUTE_M7
    fresh->latency_frames=fx_u16(image+36);
    fresh->dynamic_latency=fx_dynamic_latency(image);
    fresh->foot_cc=fx_foot_fields(image);
    fresh->category=llfx_category(image+40);
    fresh->value[LLFX_BPM]=master_bpm;
    fx_bind_sidechain(fresh);
    const uint8_t *midi=fx_midi_meta(image);
    if (midi) fresh->midi_flags=midi[0];
    if (fx_sequence(image)) {
        fresh->hold_field=fx_seq_ref(fresh,2);
        fresh->free_rate_field=fx_seq_ref(fresh,1);
        fx_bind_patterns(fresh);
    }
    if (image[33]>=3) {
        for (unsigned i=0;i<image[32];++i) {
            unsigned unit=fx_control(image,i).unit;
            if (unit==LLFX_UNIT_SYNC) fresh->sync_field=i+1;
            if (unit==LLFX_UNIT_SYNC_ENABLE) fresh->free_rate_field=i+1;
            if (unit==LLFX_UNIT_RETRIG) fresh->retrig_field=i+1;
            if (unit==LLFX_UNIT_HOLD) fresh->hold_field=i+1;
        }
    }
    if (fx_ui(image)) {
        for (unsigned i=0;i<image[32];++i)
            if (fx_ui_rule(fresh,i,2)) fresh->freeze_foot_field=i+1;
    } else if (image[6]>=4 && image[33]==2) {
        // Historical host profile encoded foot selection only in the labels.
        for (unsigned i=0;i<image[32];++i) {
            const uint8_t *d=fx_param(image,i);
            if (!memcmp(d,"FREEZE FOOT",12) && !fx_u16(d+12) && fx_u16(d+14)==2 &&
                d[18]==1 && fx_u16(d+22) && !memcmp(fx_choice(image,i,0),"OFF",4) &&
                !memcmp(fx_choice(image,i,1),"LEFT",5) && !memcmp(fx_choice(image,i,2),"RIGHT",6)) {
                fresh->freeze_foot_field=i+1;
                break;
            }
        }
    }
#endif
#if COMPUTE_M7
    if (fx_phased(image)) {
#ifdef FX_BIND_HEAD
        fresh->head=FX_BIND_HEAD;
        fresh->tail=FX_BIND_TAIL;
#else
        const uint8_t *d=split_desc(fresh), *text=d+16;
        fresh->head=(LlfxHeadProcess *)(text+fx_u16(image+30));
        fresh->tail=(LlfxTailProcess *)(text+fx_u16(d+10));
#endif
    } else if (fresh->dynamic_latency) {
        fresh->process_latency=(LlfxLatencyProcess *)(fx_payload(image)+fx_u16(image+30));
    } else
#endif
    fresh->process = FX_BIND(fx_payload(image), fx_u16(image+28), fx_u16(image+30));
    for (unsigned i = 0; i < image[32]; ++i) fx_put(image, fresh->value, i, fx_control(image,i).initial);
    // A revision that appends controls keeps compatible positional values.
    // New controls retain their declared defaults (KENTAUR MIX starts at 100).
    FxInstance *old = fx_live.slot[slot];
    if (old && fx_u32(old->image+12) == fx_u32(image+12) &&
        fx_u32(old->image+16) < fx_u32(image+16) && (old->image[32] < image[32] || (old->image[33]<3 && image[33]==3 && old->image[32]==image[32]))) {
        for (unsigned i = 0; i < old->image[32]; ++i) {
            FxControl c = fx_control(image,i);
            unsigned v = fx_get(old, i);
            if (!i && fx_u32(image+12)==0x4841524d && old->image[32]==2 && image[6]>=4)
                v=v*10u/101u; // The fixed harmonizer stored its ten intervals on a 0..100 knob.
            unsigned migrate=old->image[33]<3 && image[33]==3 && c.unit>=LLFX_UNIT_SYNC;
            if (migrate) v=fx_migrate_clock(fx_u32(image+12),i,v);
            if ((migrate || fx_control(old->image,i).unit == c.unit) && v >= c.min && v <= c.max && (v-c.min) % c.step == 0)
                fx_put(image, fresh->value, i, v);
        }
#if COMPUTE_M7
        if (old->image[33]==4 && image[33]==6 && ps_historical_schema(fresh))
            fx_put(image,fresh->value,PS_FALL,0);
#endif
        if (old->image[33]<3 && old->image[32]>=5)
            fx_migrate_glitch_grid(image,fresh->value,fx_get(old,4));
        if (fx_u32(image+12)==FX_RITMIK_ID && old->image[6]==1 && old->image[32]==8 &&
            fx_u32(old->image+16)==1 && image[6]>=4 && image[32]>=9) {
            unsigned mode=fx_get(old,0);
            if (mode<=7 && fx_control(image,0).max==3 && fx_control(image,8).max==1) {
                fx_put(image,fresh->value,0,mode>>1);
                fx_put(image,fresh->value,8,mode&1);
            }
        }
    }
#if COMPUTE_M7
    if (old && fx_u32(old->image+12)==fx_u32(image+12)) {
        int legacy=old->image[6]==1 || (old->image[33]<3 && image[33]==3) ||
                   (old->image[33]==4 && image[33]==6);
        if (!legacy || fx_metadata(image)) {
            for (unsigned i=0;i<image[32];++i) {
                const uint8_t *d=fx_metadata_control(image,i);
                // Zero-width LMD1 entries are presentation metadata only.
                // Prefer the same index when two controls share a label.
                for (unsigned pass=0;pass<old->image[32];++pass) {
                    unsigned j=i>=old->image[32] ? pass : !pass ? i : pass==i ? 0 : pass;
                    const uint8_t *previous=fx_metadata_control(old->image,j);
                    unsigned a=old->image[6]==2 || old->image[6]==3 ? 8 : 12;
                    unsigned b=image[6]==2 || image[6]==3 ? 8 : 12;
                    if (d && previous && d[1] && previous[1] ? d[0]!=previous[0] || d[1]!=previous[1] :
                        memcmp(fx_param(image,i),fx_param(old->image,j),a<b?a:b)!=0 ||
                        fx_control(image,i).unit!=fx_control(old->image,j).unit) continue;
                    if (i+1!=fresh->sync_field || fx_get(old,j))
                        fx_put(image,fresh->value,i,fx_saved_value(fx_control(image,i),fx_get(old,j)));
                    break;
                }
            }
        }
    }
        if (old && fresh->sync_field && old->sync_field && !old->free_rate_field &&
            fresh->free_rate_field && !fx_sequence(image) && fx_u32(old->image+12)==fx_u32(image+12))
            fx_put(image,fresh->value,fresh->free_rate_field-1,!!fx_get(old,old->sync_field-1));
#endif
#if COMPUTE_ADAPTIVE
    // Profile the unpublished instance. Preserve the pristine initial history.
#if COMPUTE_M7
    ps_unpack_factory(fresh);
#endif
    fresh->crc = fx_u32(image + len - 4);
#if COMPUTE_WET
#if COMPUTE_M7
    if (split_effect(fresh)) {
        if (fx_exchange(image)) fresh->value[LLFX_RESET]=1;
        // First complete IRQ measurements supersede this DMA8 trial allowance.
        fresh->ticks8=fresh->ticks16=35*FM1_TICKS_PER_US;
    } else
#endif
    if (wet_enabled(fresh)) {
        // CPU0 send/return budget. Measure real CPU0 callback peaks as usual.
        fresh->ticks8 = 5*FM1_TICKS_PER_US;
        fresh->ticks16 = 10*FM1_TICKS_PER_US;
    } else
#endif
    {
        fx_profile_sync(fresh);
#if COMPUTE_M7
        // Keep all cached instance costs in nominal-clock TIMER4 ticks.
        if (clock_domain==396) {
            fresh->ticks8=(fresh->ticks8*11+9)/10;
            fresh->ticks16=(fresh->ticks16*11+9)/10;
            for (unsigned i=0;i<3;++i) fresh->window_ticks[i]=(fresh->window_ticks[i]*11+9)/10;
        }
#endif
    }
    memset(fresh->state, 0, fx_state_bytes(image));
#endif
    return fx_assign(next,fresh,slot,parallel);
}

// Untrusted upload, boot chain and editor inputs always validate here.
static __attribute__((minsize)) unsigned fx_stage(FxSetup *next, const uint8_t *file, unsigned len, unsigned slot, unsigned parallel)
{
    if (slot >= FX_SLOTS || parallel > 1) return FX_BOUNDS;
    unsigned status = fx_validate(file, len);
    if (status) {
#if COMPUTE_ADAPTIVE
        if (status == FX_ABI) adaptive_notice("LLFX incompatible");
#endif
        return status;
    }
    return fx_stage_image(next,(FxCheckedImage){.bytes=file},slot,parallel);
}

#if COMPUTE_M7
static int chain_accepts(unsigned slot);
#endif
static unsigned fx_install(const uint8_t *file, unsigned len, unsigned slot, unsigned parallel)
{
#if COMPUTE_M7
    if (parallel && !chain_accepts(slot)) return FX_SLOT_USED;
#endif
    FxSetup next = fx_live;
    unsigned rc = fx_stage(&next, file, len, slot, parallel);
    return rc ? rc : fx_publish_loaded(&next);
}

#if COMPUTE_ADAPTIVE
// A serial-chain upload concatenates self-sized LLFX files in playing order.
static unsigned fx_serial(const uint8_t *data, unsigned size)
{
    FxSetup next = {.enabled = 0};
    unsigned slot = 0;
    while (size) {
        if (size < FX_HEADER || slot >= FX_SLOTS) return FX_BOUNDS;
        unsigned len = fx_u32(data+8);
        if (len < FX_HEADER+4 || len > size) return FX_FORMAT;
        unsigned rc = fx_stage(&next, data, len, slot++, 0);
        if (rc) return rc;
        data += len;
        size -= len;
    }
    return slot ? fx_publish_loaded(&next) : FX_FORMAT;
}
#endif

static unsigned fx_toggle(unsigned slot)
{
    FxSetup next = fx_live;
    next.enabled ^= 1u << slot;
#if COMPUTE_M7
    if (!fx_live.enabled) return fx_publish_route(&next,DMA_USER_ENABLE);
#endif
    return fx_publish_route(&next,DMA_TOGGLE);
}
