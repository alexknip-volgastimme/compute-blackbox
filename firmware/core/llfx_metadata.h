// SPDX-License-Identifier: GPL-3.0-only
// Optional metadata in the packed descriptor area. The DSP port is unchanged.
enum { FX_METADATA=128, META_HEADER=10, META_CONTROL=14, META_LAYOUT=6 };
enum { META_SEQUENCE_CONTROLS=1, META_RAW_INPUT=2, META_MIDI=4, META_MIDI_BYTES=7, META_RETAIN_BYPASS=32, META_MIN_DMA=64, META_REAL_FFT2048=128 };
// Metadata is available only in packed ABI 1.4 containers.
static __attribute__((noinline)) const uint8_t *fx_labels_end(const uint8_t *p)
{
    return p+68+24*p[32]+fx_u32(p+64);
}
static __attribute__((noinline,minsize)) const uint8_t *fx_metadata(const uint8_t *p)
{
    if (!(p[4]&FX_METADATA)) return NULL;
    const uint8_t *end=fx_labels_end(p);
    return end-fx_u16(end-2);
}

// Bit 7 is interpreted by the execution profile. Prior hosts only
// recognize it for async wet and reject it on a phased package.
static int fx_split_fft256(const uint8_t *p)
{
    const uint8_t *meta=fx_metadata(p);
    return p[35]==2 && meta && (meta[9]&META_REAL_FFT2048);
}

static unsigned fx_retained_state_bytes(const uint8_t *p)
{
    const uint8_t *meta=fx_metadata(p);
    return meta && (meta[9]&META_RETAIN_BYPASS) ? LLFX_RETAINED_STATE_BYTES : 0;
}

static int fx_raw_input_requested(const uint8_t *p)
{
    const uint8_t *meta=fx_metadata(p);
    return meta && (meta[9]&META_RAW_INPUT);
}

static const uint8_t *fx_metadata_control(const uint8_t *p,unsigned field)
{
    const uint8_t *m=fx_metadata(p);
    return m && field<p[32] ? m+META_HEADER+META_CONTROL*field : NULL;
}

static const uint8_t *fx_midi_meta(const uint8_t *p)
{
    const uint8_t *m=fx_metadata(p);
    if (!m || !(m[9]&META_MIDI)) return NULL;
    return m+META_HEADER+META_CONTROL*p[32]+(fx_wide(p) ? 1+p[32] : 0);
}

// Resource record follows MIDI and precedes migration layouts.
static const uint8_t *fx_resources(const uint8_t *p)
{
    const uint8_t *m=fx_metadata(p);
    if (!m || !(m[9]&8)) return NULL;
    return m+META_HEADER+META_CONTROL*p[32]+(fx_wide(p)?1+p[32]:0)+((m[9]&META_MIDI)?META_MIDI_BYTES:0);
}
// Must match the record order used by validation and layout lookup.
static const uint8_t *fx_dma_record(const uint8_t *p)
{
    const uint8_t *m=fx_metadata(p);
    if (!m || !(m[9]&META_MIN_DMA)) return NULL;
    return m+META_HEADER+META_CONTROL*p[32]+(fx_wide(p)?1+p[32]:0)+
        ((m[9]&META_MIDI)?META_MIDI_BYTES:0)+((m[9]&8)?7:0);
}
static int fx_match_condition(unsigned v,int mask,unsigned value)
{
    return mask ? v<16 && (value&(1u<<v)) : v==value;
}

static unsigned fx_dma_count(const uint8_t *p,const uint8_t *port)
{
    const uint8_t *d=fx_dma_record(p);
    if (!d) return 8;
    unsigned frames=d[0], count=d[1];
    const uint8_t *values=port+fx_parameter_offset(p);
    for (d+=2;count;--count,d+=5) {
        unsigned v=fx_packed_get(p,values,d[1]-1), match=fx_u16(d+3);
        if (d[0]>frames && fx_match_condition(v,d[2],match))
            frames=d[0];
    }
    return frames;
}
static int fx_dma_size(unsigned n) { return n>=8 && n<=128 && !(n&(n-1)); }

static int fx_meta_condition(const FxInstance *inst,unsigned field,int mask,unsigned value)
{
    if (!field) return 1;
    unsigned v=fx_get(inst,field-1);
    return fx_match_condition(v,mask,value);
}

static int fx_label(const uint8_t *p,unsigned n);
#include "llfx_ui.h"

static __attribute__((noinline,minsize)) unsigned fx_metadata_validate(const uint8_t *p,unsigned labels,unsigned size)
{
    const uint8_t *m=fx_param(p,p[32])+labels;
    unsigned row=META_LAYOUT+2*p[32], base=META_HEADER+META_CONTROL*p[32];
    unsigned schema_offset=base;
    if (fx_wide(p)) base+=1+p[32];
    if (size<base+2) return FX_FORMAT;
    unsigned midi_offset=base;
    if (m[9]&META_MIDI) base+=META_MIDI_BYTES;
    unsigned resource_offset=base;
    if (m[9]&8) base+=7;
    if (m[9]&META_MIN_DMA) {
        if (!FX_SPL2) return FX_ABI;
        if (size<base+4 || !fx_dma_size(m[base]) || m[base+1]>16) return FX_FORMAT;
        unsigned count=m[base+1];
        const uint8_t *d=m+base+2;
        base+=2+5*count;
        if (size<base+2) return FX_FORMAT;
        for (;count;--count,d+=5) {
            unsigned field=d[1]-1u, match=fx_u16(d+3);
            if (!fx_dma_size(d[0]) || field>=p[32] || d[2]>1) return FX_FORMAT;
            if (p[35]==2 && (field==fx_payload(p)[12] || field==fx_payload(p)[13])) return FX_FORMAT;
            const uint8_t *param=fx_param(p,field);
            if (fx_nam(p) && param[20]+param[21]>24) return FX_FORMAT;
            FxControl c=fx_control(p,field);
            if (!c.step) return FX_FORMAT;
            if (d[2]) {
                if (!match) return FX_FORMAT;
                for (unsigned v=0;v<16;++v)
                    if ((match&(1u<<v)) && (v<c.min || v>c.max || (v-c.min)%c.step)) return FX_FORMAT;
            } else if (match<c.min || match>c.max || (match-c.min)%c.step) return FX_FORMAT;
        }
    }
    if (size<base+2 || memcmp(m,"LMD1",4) || fx_u16(m+size-2)!=size ||
        m[4]>1 || (m[4] && (p[33]!=2 || p[35] || m[5]>p[32])) ||
        (!m[4] && (m[5] || fx_u16(m+6))) ||
        ((m[9]&META_SEQUENCE_CONTROLS) && !fx_sequence(p)))
        return FX_FORMAT;
    if (m[9]&META_REAL_FFT2048) {
#if FX_HARDWARE_FFT
        if (p[35]==2) {
            if (p[60]!=128) return FX_FORMAT;
        } else if (p[35]!=1 || fx_state_bytes(p)<sizeof(int32_t)*LLFX_REAL_FFT_WORDS) return FX_FORMAT;
#else
        return FX_ABI;
#endif
    }
    unsigned end=base+row*m[8];
    if (end+2>size) return FX_FORMAT;
    if (m[9]&16) {
        if (fx_ui_validate(p,m+end,size-2-end) || !!m[end+2]!=!!(m[9]&1)) return FX_FORMAT;
    } else if (end+2!=size) return FX_FORMAT;
    if (m[9]&8) {
        const uint8_t *d=m+resource_offset;
        for (unsigned j=1;j<=4;j+=3) {
            unsigned mask=fx_u16(d+j+1);
            if (d[j]>p[32] || (!d[j] && mask>1) || (d[j] && !mask)) return FX_FORMAT;
            if (mask && !fx_exchange(p) && (p[35] || fx_nam(p) || fx_u16(p+62))) return FX_ABI;
        }
    }
    if ((m[9]&META_RETAIN_BYPASS) && (p[35] || fx_nam(p) || fx_state_bytes(p)<LLFX_RETAINED_STATE_BYTES)) return FX_ABI;
    if ((m[9]&META_RAW_INPUT) && ((p[35] && !fx_phased(p)) || fx_nam(p))) return FX_ABI;
    if (m[9]&META_MIDI) {
        const uint8_t *d=m+midi_offset;
        if (fx_nam(p) || ((d[0]&4) && p[35]!=2)) return FX_ABI;
        if (!(d[0]&3) || d[0]>15 || ((d[0]&8) && (!(d[0]&2) || p[35])) || d[1]>15 || d[2]>15 || fx_u16(d+5)>511) return FX_FORMAT;
    }
    uint8_t used[256]={0}, order[256]={0};
    unsigned limit=8*fx_snapshot_bytes(p);
    unsigned schema=fx_wide(p) ? m[schema_offset] : 0;
    if (fx_wide(p) && (!!schema!=!!(p[32] && m[META_HEADER+1]))) return FX_FORMAT;
    for (unsigned i=0;i<p[32];++i) {
        const uint8_t *d=m+META_HEADER+META_CONTROL*i;
        FxControl c=fx_control(p,i);
        if (d[1]>16 || d[0]+d[1]>limit || (d[1] && c.max+!fx_wide(p)>=(1u<<d[1])) ||
            !!d[1]!=!!m[META_HEADER+1] || d[2]>=p[32] || order[d[2]]++ ||
            d[3]>p[32] || d[8]>1 || d[9]>1 || d[10]>p[32] || d[11]>1) return FX_FORMAT;
        if (fx_wide(p) && (schema ? !m[schema_offset+1+i] || m[schema_offset+1+i]>schema : m[schema_offset+1+i])) return FX_FORMAT;
        for (unsigned bit=d[0];bit<d[0]+d[1];++bit) if (used[bit]++) return FX_FORMAT;
        unsigned special=fx_u16(d+6);
        if (special && (special<=c.min || special>c.max || (special-c.min)%c.step ||
                        !fx_u16(fx_param(p,i)+22) || (special-c.min)/c.step>=255)) return FX_FORMAT;
    }
    for (unsigned i=0;i<m[8];++i) {
        const uint8_t *d=m+base+i*row;
        if ((d[0]!='P' && d[0]!='N' && d[0]!='W' && d[0]!='X') || !d[1] ||
            (d[0]!='X' && d[1]>FX_CONTROL_BITS) || !fx_u32(d+2)) return FX_FORMAT;
        unsigned old_limit=d[0]=='X' ? 256 : d[0]=='W' ? 192 : 128;
        for (unsigned k=0;k<p[32];++k) {
            const uint8_t *bits=d+META_LAYOUT+2*k;
            if (bits[1]>16 || bits[0]+bits[1]>old_limit) return FX_FORMAT;
        }
    }
    return FX_OK;
}

static __attribute__((noinline,minsize)) int fx_meta_visible(const FxInstance *inst,unsigned field)
{
    const uint8_t *d=fx_metadata_control(inst->image,field);
    return !d || (!d[8] && fx_meta_condition(inst,d[3],d[9],fx_u16(d+4)) &&
                         fx_meta_condition(inst,d[10],d[11],fx_u16(d+12)));
}

static int fx_has_stable(const uint8_t *image)
{
    const uint8_t *d=fx_metadata_control(image,0);
    return d && d[1];
}

static __attribute__((noinline,minsize)) unsigned fx_meta_order(const FxInstance *inst,unsigned rank)
{
    const uint8_t *m=fx_metadata(inst->image);
    if (m)
        for (unsigned i=0;i<inst->image[32];++i)
            if (m[META_HEADER+META_CONTROL*i+2]==rank) return i;
    return rank;
}

static unsigned fx_field_order(const FxInstance *inst,unsigned rank)
{
    if (fx_metadata(inst->image)) return fx_meta_order(inst,rank);
    return fx_pitsch(inst) ? ps_order(inst,rank) : rank;
}

static int fx_field_visible(const FxInstance *inst,unsigned field)
{
    if (fx_metadata(inst->image)) return fx_meta_visible(inst,field);
    return !fx_pitsch(inst) || ps_visible(inst,field);
}

static __attribute__((noinline,minsize)) unsigned fx_meta_promoted(const FxInstance *inst,unsigned field)
{
    const uint8_t *d=fx_metadata_control(inst->image,field);
    return d ? fx_u16(d+6) : 0;
}

// Stable snapshot fields use zero as absent. An existing out-of-range value
// remains available to a later rollback if the user leaves the knob untouched.
static unsigned fx_saved_value(FxControl c,unsigned value)
{
    if (value<c.min) return c.min;
    if (value>c.max) return c.max;
    return c.min+((value-c.min+c.step/2)/c.step)*c.step;
}

static void fx_stable_bits(uint8_t *bytes,unsigned bit,unsigned width,unsigned value)
{
    for (unsigned i=0;i<width;++i,++bit) {
        unsigned mask=1u<<(bit&7);
        bytes[bit/8]=(bytes[bit/8]&~mask) | ((value&1) ? mask : 0);
        value>>=1;
    }
}

static void fx_stable_pack(const FxInstance *inst,uint8_t *bytes,int preserve)
{
    for (unsigned i=0;i<inst->image[32];++i) {
        const uint8_t *d=fx_metadata_control(inst->image,i);
        unsigned value=fx_get(inst,i), prev=llfx_bits(bytes,d[0],d[1]);
        if (!preserve || !prev || value!=fx_saved_value(fx_control(inst->image,i),prev-1))
            fx_stable_bits(bytes,d[0],d[1],value+1);
    }
}

static unsigned fx_stable_schema(const uint8_t *image)
{
    const uint8_t *m=fx_metadata(image);
    return m && fx_wide(image) ? m[META_HEADER+META_CONTROL*image[32]] : 0;
}

static unsigned fx_stable_since(const uint8_t *image,unsigned field)
{
    const uint8_t *m=fx_metadata(image);
    return m && fx_wide(image) ? m[META_HEADER+META_CONTROL*image[32]+1+field] : 1;
}

// Wide stable snapshots use the stored schema revision to identify fields
// that exist. Zero is an ordinary value, including in one-bit fields.
static void fx_stable_pack_wide(const FxInstance *inst,uint8_t *bytes,unsigned previous_schema)
{
    for (unsigned i=0;i<inst->image[32];++i) {
        const uint8_t *d=fx_metadata_control(inst->image,i);
        unsigned value=fx_get(inst,i), prev=llfx_bits(bytes,d[0],d[1]);
        if (previous_schema<fx_stable_since(inst->image,i) ||
            value!=fx_saved_value(fx_control(inst->image,i),prev))
            fx_stable_bits(bytes,d[0],d[1],value);
    }
}

static void fx_stable_expand(const FxInstance *inst,uint8_t *wide,const uint8_t *legacy,unsigned limit)
{
    for (unsigned i=0;i<inst->image[32];++i) {
        const uint8_t *d=fx_metadata_control(inst->image,i);
        unsigned value=fx_get(inst,i);
        unsigned prev=d[0]+d[1]<=limit ? llfx_bits(legacy,d[0],d[1]) : 0;
        if (prev && value==fx_saved_value(fx_control(inst->image,i),prev-1)) value=prev-1;
        fx_stable_bits(wide,d[0],d[1],value);
    }
}

static const uint8_t *fx_legacy_layout(const uint8_t *p,unsigned tag,unsigned count,uint32_t hash)
{
    const uint8_t *m=fx_metadata(p);
    if (!m) return NULL;
    const uint8_t *d=m+META_HEADER+META_CONTROL*p[32];
    if (fx_wide(p)) d+=1+p[32];
    if (m[9]&META_MIDI) d+=META_MIDI_BYTES;
    if (m[9]&8) d+=7;
    if (m[9]&META_MIN_DMA) d+=2+5*d[1];
    for (unsigned i=0;i<m[8];++i,d+=META_LAYOUT+2*p[32])
        if (d[0]==tag && d[1]==count && (!hash || hash==fx_u32(d+2))) return d+META_LAYOUT;
    return NULL;
}

static unsigned fx_snapshot_value(const FxInstance *inst,const uint8_t *bytes,unsigned field,
                                  int stable,const uint8_t *layout,unsigned schema)
{
    FxControl c=fx_control(inst->image,field);
    const uint8_t *d=stable ? fx_metadata_control(inst->image,field) : layout ? layout+2*field : NULL;
    if (!d || !d[1]) return c.initial;
    unsigned v=llfx_bits(bytes,d[0],d[1]);
    if (schema) return schema<fx_stable_since(inst->image,field) ? c.initial : fx_saved_value(c,v);
    return stable && !v ? c.initial : fx_saved_value(c,v-stable);
}
