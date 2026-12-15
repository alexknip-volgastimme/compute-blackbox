// SPDX-License-Identifier: GPL-3.0-only
#include "../../modules/pedal-effects/cab-ir/mono_fft.h"
#include "hwdsp_sine.inc"

enum { HD_FFT_N=2048, HD_VEC_N=512, HD_SRC_IN=192, HD_SRC_OUT=400 };
enum { HD_TEST_FFT=1, HD_TEST_VECTOR, HD_TEST_EQ, HD_TEST_SRC, HD_TEST_ALL, HD_TEST_OVERLAP };
enum { HD_OK, HD_UNSUPPORTED, HD_TIMED_OUT, HD_DISABLED, HD_BAD_RESULT };
enum { HD_ROWS=90, HD_ROW_WORDS=14 };
typedef struct {
    uint32_t test, size, variant, status;
    uint32_t setup, accelerator, poll_cpu, cpu_reference;
    int32_t result, detail, extra, aux;
    uint32_t first, second;
} HdRow;
_Static_assert(sizeof(HdRow) == HD_ROW_WORDS*4, "Hardware DSP report row");

typedef struct {
    uint32_t descriptor[8] __attribute__((aligned(16)));
    union {
        struct { int32_t hw[2*HD_FFT_N]; IrPair sw[HD_FFT_N]; } fft;
        struct { int32_t x[2*HD_VEC_N], y[2*HD_VEC_N], z[2*HD_VEC_N], ref[2*HD_VEC_N]; } vec;
        struct {
            int32_t fft[512];
            union { int32_t w[64]; int16_t s[128]; float f[64]; } eq_in, eq_out;
            uint32_t eq_spill[6*8];
            int16_t pcm[2*HD_SRC_IN], split[2*HD_SRC_OUT], whole[2*HD_SRC_OUT];
            int16_t history[48];
        } small;
    };
    HdRow rows[HD_ROWS];
} HdWorkspace;

static unsigned hd_unavailable;

static uint32_t hd_cpu_since(CpuStamp start)
{
    CpuStamp end=cpu_stamp();
    uint32_t elapsed=end.tick-start.tick, irq=end.interrupts-start.interrupts;
    return elapsed > irq ? elapsed-irq : 0;
}

static unsigned hd_wait(HdJob *job, HdRow *row)
{
    if (row->status) return 0;
    CpuStamp start=cpu_stamp();
    unsigned state;
    do { state=hd_poll(job); } while (state == HD_WAIT);
    row->poll_cpu+=hd_cpu_since(start);
    row->accelerator+=job->ticks;
    if (state == HD_DONE) return 1;
    hd_unavailable |= 1u<<job->unit;
    row->status=HD_TIMED_OUT;
    return 0;
}

static uint32_t hd_abs(int32_t x) { return x < 0 ? 0u-(uint32_t)x : (uint32_t)x; }

static unsigned hd_max(unsigned a, unsigned b) { return a > b ? a : b; }

static int hd_ready(unsigned unit, HdRow *row)
{
    if (!(hd_unavailable & (1u<<unit))) return 1;
    row->status=HD_DISABLED;
    return 0;
}

static int32_t hd_sample(unsigned i)
{
    // Deterministic bounded signal with non-zero DC and Nyquist components.
    return (int32_t)(((i*4051u+1217u) ^ (i*163u)) & 16383u)-8192;
}

static float hd_sine(unsigned phase)
{
    phase &= 2047;
    unsigned half = phase & 1023;
    float value = hwdsp_sine[half <= 512 ? half : 1024-half];
    return phase < 1024 ? value : -value;
}

static void hd_sw_fft(IrPair *x, unsigned n, int inverse)
{
    if (n <= 256) {
        ir_fft(x,n,inverse,hwdsp_cab_sine);
        return;
    }
    for (unsigned i=1,j=0; i<n; ++i) {
        unsigned bit=n>>1;
        while (j & bit) { j^=bit; bit>>=1; }
        j^=bit;
        if (j>i) { IrPair t=x[i]; x[i]=x[j]; x[j]=t; }
    }
    for (unsigned len=2; len<=n; len*=2) {
        for (unsigned j=0; j<len/2; ++j) {
            unsigned phase=j*(2048/len);
            float c=hd_sine(phase+512), s=hd_sine(phase)*(inverse ? 1.f : -1.f);
            for (unsigned a=j; a<n; a+=len) {
                unsigned b=a+len/2;
                float r=c*x[b].r-s*x[b].i, i=c*x[b].i+s*x[b].r;
                x[b]=(IrPair){x[a].r-r,x[a].i-i};
                x[a]=(IrPair){x[a].r+r,x[a].i+i};
            }
        }
    }
}

static HdJob hd_fft_buffer(HdWorkspace *w, uint32_t con, int32_t *buf)
{
    w->descriptor[0]=con | 1u;
    w->descriptor[1]=w->descriptor[2]=HD_ADDR(buf);
    w->descriptor[3]=0;
    return hd_fft_launch(w->descriptor,0,0);
}

static void hd_test_fft(HdWorkspace *w, HdRow *r, unsigned index)
{
    unsigned real=index%2, size=index/2, n=32u<<size;
    r->size=n; r->variant=real;
    const uint32_t *cfg=hd_fft_config[size][real];
    if (!cfg[0]) { r->status=HD_UNSUPPORTED; return; }
    if (!hd_ready(HD_FFT_UNIT,r)) return;

    int32_t *hw=w->fft.hw;
    IrPair *sw=w->fft.sw;
    unsigned words=real ? n : 2*n;
    // CAB's real postpass indexes its 128-frame partition table.
    int packed=real && n<=256;
    CpuStamp start=cpu_stamp();
    for (unsigned i=0; i<words; ++i) hw[i]=hd_sample(i);
    HdJob job=hd_fft_buffer(w,cfg[0],hw);
    r->setup=hd_cpu_since(start);
    if (!hd_wait(&job,r)) return;
    r->first=job.ticks;

    for (unsigned i=0; i<n; ++i)
        sw[i]=(IrPair){hd_sample(real && !packed ? i : 2*i),
                       real && !packed ? 0 : hd_sample(2*i+1)};
    start=cpu_stamp();
    if (packed) real_fft(sw,n/2,0,hwdsp_cab_sine);
    else hd_sw_fft(sw,n,0);
    r->cpu_reference=hd_cpu_since(start);
    unsigned error=0, bins=real ? n/2+1 : n;
    for (unsigned i=0; i<bins; ++i) {
        IrPair expected=sw[i];
        if (packed && i==0) expected.i=0;
        if (packed && i==n/2) expected=(IrPair){sw[0].i,0};
        unsigned re=hd_abs(hw[2*i]-(int32_t)expected.r);
        unsigned im=hd_abs(hw[2*i+1]-(int32_t)expected.i);
        error=hd_max(error,hd_max(re,im));
    }
    r->result=error;
    start=cpu_stamp();
    if (real) hw[1]=hw[n+1]=0;
    job=hd_fft_buffer(w,cfg[1],hw);
    r->setup+=hd_cpu_since(start);
    if (!hd_wait(&job,r)) return;
    r->second=job.ticks;
    error=0;
    for (unsigned i=0; i<words; ++i) error=hd_max(error,hd_abs(hw[i]-hd_sample(i)));
    r->detail=error;
    start=cpu_stamp();
    if (packed) real_fft(sw,n/2,1,hwdsp_cab_sine);
    else hd_sw_fft(sw,n,1);
    r->cpu_reference+=hd_cpu_since(start);

    // Drive DC over the signed 29-bit boundary. The wrapped signature is recorded
    // separately from the safe-range comparison and is outside the timing above.
    for (unsigned i=0; i<words; ++i) hw[i]=real || !(i&1) ? (1<<24)+123 : 0;
    HdRow overflow={0};
    job=hd_fft_buffer(w,cfg[0],hw);
    if (!hd_wait(&job,&overflow)) r->status=overflow.status;
    else r->extra=hw[0];
    r->aux=words*4+(real ? 8 : 0);
    if (!r->status && (r->result>32 || r->detail>32)) r->status=HD_BAD_RESULT;
}

enum { HD_MUL, HD_COMPLEX_MUL, HD_COMPLEX_MAC, HD_DOT, HD_SCALE, HD_ENERGY, HD_WINDOW, HD_VEC_OPS };
static const uint32_t hd_vec_con[] = {
    1, 2, 2 | (1u<<15), 1 | (1u<<5), 3 | (1u<<14) | (1u<<17),
    3 | (1u<<14) | (1u<<18), 1
};

static int32_t hd_round15(int64_t p)
{
    return p>=0 ? (int32_t)((p+16384)>>15) : -(int32_t)((16384-p)>>15);
}

static void hd_sw_vector(HdWorkspace *w, unsigned n, unsigned op)
{
    const int32_t *x=w->vec.x, *y=w->vec.y;
    int32_t *out=w->vec.ref;
    int complex=op==HD_COMPLEX_MUL || op==HD_COMPLEX_MAC, mac=op==HD_COMPLEX_MAC;
    int64_t dot=0;
    for (unsigned i=0; i<n; ++i) {
        if (complex) {
            unsigned j=2*i;
            int64_t ar=x[j], ai=x[j+1], br=y[j], bi=y[j+1];
            out[j]=hd_round15(ar*br-ai*bi)+(mac ? hd_sample(j+17) : 0);
            out[j+1]=hd_round15(ar*bi+ai*br)+(mac ? hd_sample(j+18) : 0);
        } else if (op==HD_ENERGY) {
            int64_t a=x[2*i], b=x[2*i+1];
            out[i]=hd_round15(a*a+b*b);
        } else if (op==HD_DOT) {
            dot+=(int64_t)x[i]*y[i];
        } else {
            out[i]=hd_round15((int64_t)x[i]*(op==HD_SCALE ? 24576 : y[i]));
        }
    }
    if (op==HD_DOT) out[0]=hd_round15(dot);
}

static void hd_test_vector(HdWorkspace *w, HdRow *r, unsigned index)
{
    unsigned op=index%HD_VEC_OPS, n=8u<<(index/HD_VEC_OPS);
    r->size=n; r->variant=op;
    if (!hd_ready(HD_FFT_UNIT,r)) return;
    int complex=op==HD_COMPLEX_MUL || op==HD_COMPLEX_MAC;
    unsigned input=n*(complex || op==HD_ENERGY ? 2 : 1);
    CpuStamp start=cpu_stamp();
    for (unsigned i=0; i<input; ++i) {
        w->vec.x[i]=hd_sample(i);
        w->vec.y[i]=op==HD_WINDOW ? (int32_t)(16384.f*(1.f-hd_sine(512+i*2048/n))) : hd_sample(i+141);
        w->vec.z[i]=hd_sample(i+17);
    }
    uint32_t *d=w->descriptor;
    d[0]=hd_vec_con[op] | (2u<<6) | (2u<<8) | (2u<<10);
    d[1]=HD_ADDR(w->vec.x); d[2]=HD_ADDR(w->vec.y); d[3]=HD_ADDR(w->vec.z);
    d[4]=(15u<<24) | (1u<<12) | (op==HD_ENERGY ? 2*n : n);
    d[5]=d[6]=d[7]=0;
    HdJob job=hd_fft_launch(d,1,24576);
    r->setup=hd_cpu_since(start);
    if (!hd_wait(&job,r)) return;
    start=cpu_stamp();
    hd_sw_vector(w,n,op);
    r->cpu_reference=hd_cpu_since(start);
    unsigned count=op==HD_DOT ? 1 : n*(complex ? 2 : 1), error=0;
    for (unsigned i=0; i<count; ++i) error=hd_max(error,hd_abs(w->vec.z[i]-w->vec.ref[i]));
    r->result=error;
    r->aux=(2*input+count)*4+32;
    if (error) r->status=HD_BAD_RESULT;
}

typedef union { float f; uint32_t u; } HdFloat;

static void hd_eq_coefficients(unsigned slot, const float *c, int reset)
{
    volatile uint32_t *dst=HD_EQ_RAM+8*slot;
    for (unsigned j=0; j<5; ++j) dst[j]=((HdFloat){.f=c[j]}).u;
    if (reset) dst[5]=dst[6]=dst[7]=0;
}

static float hd_biquad(float x, const float *c, float *s)
{
    float y=c[0]*x+s[0];
    s[0]=c[0]*c[4]*x+c[3]*y+s[1];
    s[1]=c[0]*c[2]*x+c[1]*y;
    return y;
}

static void hd_test_eq(HdWorkspace *w, HdRow *r, unsigned index)
{
    unsigned n=8u<<(index%3), variant=index/3;
    unsigned ch=variant==0 ? 1 : 2, sections=variant==0 ? 1 : 3;
    // 5 kHz low-pass at Q=20, then a small gain change with retained history.
    // The other sections implement simple low-pass and high-pass transfer functions.
    float c[][5]={{.101784f,-.970018f,1,1.563f,2},
                  {.5f,0,0,.5f,0}, {.75f,0,0,.25f,-1}};
    const float right[][5]={{.25f,0,0,.75f,0},{.75f,0,0,0,0},{1,0,0,0,0}};
    float state[6][2]={{0}};
    r->size=n; r->variant=variant;
    if (!hd_ready(HD_EQ_UNIT,r)) return;
    float peak_error=0, edit_delta=0, before_edit=0;
    memset(w->small.eq_spill,0,sizeof w->small.eq_spill);
    for (unsigned block=0; block<4; ++block) {
        CpuStamp start=cpu_stamp();
        if (block==2) {
            float left=2048.f*hd_sine(block*n*163u);
            for (unsigned j=0; j<sections; ++j) {
                float shadow[]={state[j][0],state[j][1]};
                left=hd_biquad(left,c[j],shadow);
            }
            before_edit=left;
            c[0][0]*=.8f;
        }
        if (block==0 || block==2)
            for (unsigned slot=0; slot<ch*sections; ++slot)
                hd_eq_coefficients(slot,slot<sections ? c[slot] : right[slot-sections],block==0);
        for (unsigned i=0; i<n*ch; ++i) {
            unsigned frame=block*n+i/ch;
            int32_t x=i%ch==0 ? (int32_t)(2048.f*hd_sine(frame*163u)) :
                      block>=2 ? (int32_t)(1024.f*hd_sine(frame*107u)) : 0;
            if (variant==0) w->small.eq_in.s[i]=(int16_t)x;
            if (variant==1) w->small.eq_in.w[i]=x;
            if (variant==2) w->small.eq_in.f[i]=(float)x;
        }
        HdJob job=hd_eq_launch(&w->small.eq_in,&w->small.eq_out,w->small.eq_spill,n,ch,sections,variant);
        r->setup+=hd_cpu_since(start);
        if (!hd_wait(&job,r)) return;

        float reference[64];
        start=cpu_stamp();
        for (unsigned i=0; i<n*ch; ++i) {
            float x=variant==0 ? w->small.eq_in.s[i] :
                    variant==1 ? (float)w->small.eq_in.w[i] : w->small.eq_in.f[i];
            unsigned slot=(i%ch)*sections;
            for (unsigned j=0; j<sections; ++j) x=hd_biquad(x,slot ? right[j] : c[j],state[slot+j]);
            reference[i]=x;
        }
        r->cpu_reference+=hd_cpu_since(start);
        for (unsigned i=0; i<n*ch; ++i) {
            float y=variant==0 ? w->small.eq_out.s[i] :
                    variant==1 ? (float)w->small.eq_out.w[i] : w->small.eq_out.f[i];
            if (!(y>=-1000000000.f && y<=1000000000.f)) { r->status=HD_BAD_RESULT; return; }
            float error=y-reference[i];
            if (error<0) error=-error;
            if (error>peak_error) peak_error=error;
            if (ch==2 && (i&1) && block<2) r->extra=hd_max(r->extra,(unsigned)(y<0 ? -y : y));
            if (block==2 && i==0) edit_delta=y-before_edit;
        }
    }
    r->result=(int32_t)(1000.f*peak_error+.5f);
    r->detail=(int32_t)edit_delta;
    r->aux=ch*sections*32; // EQ-local coefficient and state storage
    if (r->result>1500 || r->extra) r->status=HD_BAD_RESULT;
}

static int hd_src_stream(HdWorkspace *w, HdRow *r, unsigned size, unsigned in_hz,
                         unsigned out_hz, int16_t *out, uint32_t *carry)
{
    unsigned produced=0;
    CpuStamp start=cpu_stamp();
    memset(w->small.history,0,sizeof w->small.history);
    *carry=0;
    for (unsigned i=0; i<HD_SRC_IN; i+=size) {
        unsigned room=HD_SRC_OUT-produced;
        HdJob job=hd_src_launch(w->small.pcm+2*i,out+2*produced,w->small.history,size,
                                room,in_hz,out_hz,*carry);
        r->setup+=hd_cpu_since(start);
        if (!hd_wait(&job,r)) return -1;
        start=cpu_stamp();
        unsigned left=HD_SRC[7];
        if (HD_SRC[5] || !left || left>room) { r->status=HD_BAD_RESULT; return -1; }
        produced+=room-left;
        *carry=job.register_value & ((0x1ffffu<<8) | (31u<<26));
    }
    r->setup+=hd_cpu_since(start);
    return produced;
}

static unsigned hd_src_reference(HdWorkspace *w, unsigned count, unsigned in_hz, unsigned out_hz)
{
    UsbAsrcBlock block={0};
    block.step=(in_hz*65536u)/out_hz;
    unsigned phase=0, ticks=0;
    for (unsigned at=0; at<count;) {
        unsigned n=count-at;
        block.count=n<16 ? n : 16;
        block.phase=phase&65535;
        unsigned base=phase>>16;
        for (unsigned i=0; i<44; ++i) {
            unsigned input=base+i;
            int16_t l=0, r=0;
            if (input<HD_SRC_IN) { l=w->small.pcm[2*input]; r=w->small.pcm[2*input+1]; }
            block.input[i]=(uint16_t)l | ((uint32_t)(uint16_t)r<<16);
        }
        CpuStamp start=cpu_stamp();
        usb_filter_block(&block);
        ticks+=hd_cpu_since(start);
        at+=block.count;
        phase+=block.count*block.step;
    }
    return ticks;
}

static void hd_test_src(HdWorkspace *w, HdRow *r, unsigned index)
{
    static const unsigned rates[][2]={{48000,44100},{44100,48000},{48000,24000},{24000,48000}};
    unsigned rate=index/4, test=index%4;
    unsigned n=test<3 ? 8u<<test : 16;
    unsigned in_hz=rates[rate][0], out_hz=rates[rate][1];
    r->size=n; r->variant=index;
    if (!hd_ready(HD_SRC_UNIT,r)) return;
    CpuStamp input=cpu_stamp();
    for (unsigned i=0; i<HD_SRC_IN; ++i) {
        if (test<3) {
            w->small.pcm[2*i]=i==16 ? 16384 : 0;
            w->small.pcm[2*i+1]=i==16 ? 8 : 0;
        } else {
            // Passband at Fs/16; stopband stimulus at 0.4375 Fs.
            w->small.pcm[2*i]=(int16_t)(16000.f*hd_sine(i*128));
            w->small.pcm[2*i+1]=(int16_t)(16000.f*hd_sine(i*896));
        }
    }
    r->setup=hd_cpu_since(input);
    uint32_t carry;
    int produced=hd_src_stream(w,r,n,in_hz,out_hz,w->small.split,&carry);
    if (produced<0) return;
    r->cpu_reference=hd_src_reference(w,(unsigned)produced,in_hz,out_hz);
    HdRow single={0};
    uint32_t whole_state;
    int whole=hd_src_stream(w,&single,HD_SRC_IN,in_hz,out_hz,w->small.whole,&whole_state);
    if (whole<0) { r->status=single.status; return; }
    r->result=produced;
    unsigned error=0, peak=0, high=0, peak_at=0;
    for (int i=0; i<produced && i<whole; ++i) {
        for (unsigned c=0; c<2; ++c)
            error=hd_max(error,hd_abs(w->small.split[2*i+c]-w->small.whole[2*i+c]));
        if (test==3 && i<produced/3) continue;
        unsigned l=hd_abs(w->small.split[2*i]), h=hd_abs(w->small.split[2*i+1]);
        if (l>peak) { peak=l; peak_at=i; }
        high=hd_max(high,h);
    }
    r->detail=(int32_t)error;
    r->extra=test==3 ? (int32_t)peak : (int32_t)peak_at;
    r->aux=(int32_t)high;
    unsigned expected=(HD_SRC_IN*out_hz+in_hz-1)/in_hz;
    r->first=expected;
    r->second=(carry>>8)&0x1ffffu;
    if (produced!=(int)expected || produced!=whole || carry!=whole_state || error>2)
        r->status=HD_BAD_RESULT;
}

static void hd_test_overlap(HdWorkspace *w, HdRow *r, unsigned index)
{
    r->size=256; r->variant=index;
    for (unsigned unit=0; unit<HD_UNITS; ++unit)
        if (!hd_ready(unit,r)) return;
    CpuStamp start=cpu_stamp();
    memset(&w->small,0,sizeof w->small);
    w->small.fft[0]=1234;
    w->small.eq_in.w[0]=4096;
    w->small.pcm[0]=16384;
    const float pass[]={1,0,0,0,0};
    hd_eq_coefficients(0,pass,1);

    // Independent buffers and doorbells. FFT and Vector share the first unit.
    HdJob job[HD_UNITS];
    job[HD_FFT_UNIT]=hd_fft_buffer(w,hd_fft_config[3][0][0],w->small.fft);
    job[HD_EQ_UNIT]=hd_eq_launch(&w->small.eq_in,&w->small.eq_out,w->small.eq_spill,32,1,1,1);
    job[HD_SRC_UNIT]=hd_src_launch(w->small.pcm,w->small.split,w->small.history,32,64,48000,44100,0);
    r->aux=(!(HD_FFT[0]&(1u<<7))) | ((!(HD_EQ[0]&(1u<<31)))<<1) | ((!(HD_SRC[0]&(1u<<7)))<<2);
    r->setup=hd_cpu_since(start);
    unsigned pending=(1u<<HD_UNITS)-1;
    start=cpu_stamp();
    do {
        for (unsigned unit=0; unit<HD_UNITS; ++unit) {
            if (!(pending & (1u<<unit))) continue;
            unsigned state=hd_poll(&job[unit]);
            if (state==HD_WAIT) continue;
            pending&=~(1u<<unit);
            if (state==HD_TIMEOUT) {
                r->status=HD_TIMED_OUT;
                hd_unavailable|=1u<<unit;
            }
        }
    } while (pending);
    r->poll_cpu=hd_cpu_since(start);
    r->result=job[HD_FFT_UNIT].ticks;
    r->detail=job[HD_EQ_UNIT].ticks;
    r->extra=job[HD_SRC_UNIT].ticks;
    r->accelerator=fm1_ticks()-job[HD_FFT_UNIT].start;
    if (!r->status && (w->small.fft[2]!=1234 || w->small.eq_out.w[0]!=4096 || HD_SRC[7]!=34))
        r->status=HD_BAD_RESULT;
}
