// SPDX-License-Identifier: GPL-3.0-only
#include "split.h"
#include "wet.h"
#include "mono_fft.h"

// Same packed DC/Nyquist layout as the immutable LIR1 partitions.
typedef struct {
    float scale;
    int16_t bin[2*IR_BLOCK];
} Spectrum;
typedef struct {
    Spectrum history[IR_LATE];
    float overlap[IR_BLOCK];
    unsigned cursor, valid, partition;
} CabinetTail;
_Static_assert(sizeof(CabinetTail) == 31484, "manifest tail state_bytes");

// The host publishes the return only after the final phase. Borrow the
// stereo space for the packed real spectrum until then.
typedef union {
    IrPair spectrum[IR_BLOCK];
    float pcm[2*IR_BLOCK];
} CabinetReturn;

INLINE float peak_pair(float peak, IrPair x)
{
    float r=__builtin_fabsf(x.r), i=__builtin_fabsf(x.i);
    if (r>peak) peak=r;
    return i>peak ? i : peak;
}

INLINE float forward(const LlfxWetPort **available, IrPair *work, float peak, const float *sine)
{
    const LlfxWetPort *port=*available;
    if (port) {
        // Only 128 of the 256 samples are nonzero. Even at DC this
        // leaves room below the accelerator's signed 29-bit limit.
        int32_t *fft=port->fft_buffer;
        float gain=1048576.f/peak;
        for (unsigned k=0; k<IR_BLOCK/2; ++k) {
            fft[2*k]=(int32_t)(work[k].r*gain);
            fft[2*k+1]=(int32_t)(work[k].i*gain);
        }
        for (unsigned k=IR_BLOCK; k<2*IR_BLOCK; ++k) fft[k]=0;
        if (llfx_real_fft256(port,0)==LLFX_FFT_READY) {
            work[0]=(IrPair){fft[0],fft[2*IR_BLOCK]};
            for (unsigned k=1; k<IR_BLOCK; ++k)
                work[k]=(IrPair){fft[2*k],fft[2*k+1]};
            return 1.f/gain;
        }
        // A combined phase can also finish the same block in this call.
        *available=0;
    }
    real_fft(work,IR_BLOCK,0,sine);
    return 1.f;
}

INLINE void inverse(const LlfxWetPort *port, IrPair *work, const float *sine)
{
    if (port) {
        float peak=1.e-20f;
        for (unsigned k=0; k<IR_BLOCK; ++k) peak=peak_pair(peak,work[k]);
        float gain=134217728.f/peak;
        int32_t *fft=port->fft_buffer;
        fft[0]=(int32_t)(work[0].r*gain);
        fft[2*IR_BLOCK]=(int32_t)(work[0].i*gain);
        fft[1]=fft[2*IR_BLOCK+1]=0;
        for (unsigned k=1; k<IR_BLOCK; ++k) {
            fft[2*k]=(int32_t)(work[k].r*gain);
            fft[2*k+1]=(int32_t)(work[k].i*gain);
        }
        if (llfx_real_fft256(port,1)==LLFX_FFT_READY) {
            // Software inverse is unnormalized with a 128-point
            // complex core. Hardware real IFFT normalizes by 256.
            float scale=IR_BLOCK/gain;
            for (unsigned k=0; k<IR_BLOCK; ++k)
                work[k]=(IrPair){fft[2*k]*scale,fft[2*k+1]*scale};
            return;
        }
    }
    real_fft(work,IR_BLOCK,1,sine);
}

INLINE void start(CabinetTail *s, IrPair *work, IrKernel ir, const LlfxTailJob *job,
                  const LlfxWetPort **available)
{
    if (job->reset) {
        s->cursor = s->valid = 0;
        for (unsigned k=0; k<IR_BLOCK; ++k) s->overlap[k]=0;
    }
    float peak=1.e-20f;
    for (unsigned k=0; k<IR_BLOCK/2; ++k) {
        IrPair x={llfx_mono(job->input+4*k),llfx_mono(job->input+4*k+2)};
        work[k]=x;
        work[k+IR_BLOCK/2]=(IrPair){0};
        peak=peak_pair(peak,x);
    }
    float input_scale=forward(available,work,peak,ir.sine);
    Spectrum *dst = &s->history[s->cursor];
    peak=1.e-20f;
    for (unsigned k=0; k<IR_BLOCK; ++k) peak=peak_pair(peak,work[k]);
    dst->scale = peak*(1.f/32767)*input_scale;
    float gain = 32767.f/peak;
    for (unsigned k=0; k<IR_BLOCK; ++k) {
        float r=work[k].r*gain, i=work[k].i*gain;
        dst->bin[2*k]=(int)(r+(r<0 ? -.5f : .5f));
        dst->bin[2*k+1]=(int)(i+(i<0 ? -.5f : .5f));
        work[k]=(IrPair){0};
    }
    if (s->valid<ir.large) ++s->valid;
    s->partition=0;
}

void llfx_tail(void *state, const LlfxTailJob *job)
{
    CabinetTail *s=state;
    IrKernel ir=ir_kernel(job->resource,job->constants);
    if (!ir.large) {
        if (job->end==4)
            for (unsigned i=0; i<2*IR_BLOCK; ++i) job->output[i]=0;
        return;
    }
    CabinetReturn *result=(CabinetReturn *)job->output;
    IrPair *work=result->spectrum;
    const LlfxWetPort *port=llfx_wet_port(job->parameters);
    if (!job->begin) start(s,work,ir,job,&port);
    unsigned end=(ir.large*job->end+3)/4;
    while (s->partition<end && s->partition<s->valid) {
        unsigned p=s->partition++;
        unsigned index=s->cursor>=p ? s->cursor-p : s->cursor+ir.large-p;
        const Spectrum *x=&s->history[index];
        const IrLargeKernel *h=&ir.late[p];
        float scale=x->scale*h->scale/IR_BLOCK;
        work[0].r += (x->bin[0]*h->bin[0])*scale;
        work[0].i += (x->bin[1]*h->bin[1])*scale;
        // History magnitudes are at most 32767, so even two signed
        // products with a kernel bin of -32768 fit in int32_t.
        for (unsigned k=1; k<IR_BLOCK; ++k) {
            int xr=x->bin[2*k], xi=x->bin[2*k+1], hr=h->bin[2*k], hi=h->bin[2*k+1];
            work[k].r += (xr*hr-xi*hi)*scale;
            work[k].i += (xr*hi+xi*hr)*scale;
        }
    }
    if (job->end!=4) return;
    inverse(port,work,ir.sine);
    for (unsigned k=0; k<IR_BLOCK; ++k) {
        result->pcm[k]+=s->overlap[k];
        s->overlap[k]=result->pcm[k+IR_BLOCK];
    }
    for (unsigned k=IR_BLOCK; k--;) {
        float y=result->pcm[k];
        result->pcm[2*k]=result->pcm[2*k+1]=y;
    }
    if (++s->cursor==ir.large) s->cursor=0;
}
