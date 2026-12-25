// SPDX-License-Identifier: GPL-3.0-only
// Host reference for the LLFX worker port. Native MMIO runs in COMPUMULATOR.
#include <math.h>
#include <string.h>
#include "wet.h"

unsigned reference_fft(int32_t *buffer,unsigned submit)
{
    enum { N=LLFX_REAL_FFT2048 };
    if (!submit) return LLFX_FFT_READY;
    double re[N], im[N]={0};
    for (unsigned i=0,j=0;i<N;++i) {
        re[j]=buffer[i];
        unsigned bit=N/2;
        while (bit && (j&bit)) { j^=bit; bit>>=1; }
        j^=bit;
    }
    for (unsigned n=2;n<=N;n*=2)
        for (unsigned j=0;j<n/2;++j) {
            double angle=-6.283185307179586*j/n, c=cos(angle), s=sin(angle);
            for (unsigned i=j;i<N;i+=n) {
                unsigned k=i+n/2;
                double r=re[k]*c-im[k]*s, q=re[k]*s+im[k]*c;
                re[k]=re[i]-r; im[k]=im[i]-q;
                re[i]+=r; im[i]+=q;
            }
        }
    for (unsigned j=0;j<=N/2;++j) {
        buffer[2*j]=(int32_t)round(re[j]);
        buffer[2*j+1]=(int32_t)round(im[j]);
    }
    return LLFX_FFT_PENDING;
}

uint16_t returned_envelope[128];

void process_with_fft(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    uint8_t params[LLFX_AUX_PORT_BYTES]={0};
    // Include the extended control snapshot as well as the original host
    // context. The fixture supplies LLFX_WET_PORT_OFFSET bytes on the host.
    memcpy(params,p,LLFX_WET_PORT_OFFSET);
    LlfxWetPort services={returned_envelope,state,reference_fft};
    const LlfxWetPort *port=&services;
    memcpy(params+LLFX_WET_PORT_OFFSET,&port,sizeof port);
    llfx_process(state,params,pcm,frames);
}
