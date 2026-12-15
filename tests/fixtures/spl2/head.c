// SPDX-License-Identifier: GPL-3.0-only
#include "probe.h"

void llfx_head(void *state,const LlfxHeadContext *ctx,int32_t *pcm,unsigned n)
{
    Head *h=state;
    const LlfxCapture *capture=llfx_capture(ctx);
    const Reply *reply=llfx_result(ctx);
    const int32_t *raw=llfx_raw_input(ctx->parameters);
    int peak=0;
    for (unsigned i=0;i<n;++i) {
        int x=raw ? llfx_raw_input_sample(raw,i,0) : pcm[2*i];
        if (x>peak) peak=x;
        // Only mode 2 uses analysis to change the current dry signal.
        if (ctx->parameters[0]==2 && reply) pcm[2*i]=llfx_audio_sample(pcm[2*i]+reply->value);
    }
    h->frames=(ctx->reset ? 0 : h->frames)+n;
    h->peak=peak;
    h->value=reply ? reply->value : 0;
    h->count=reply ? reply->count : 0;
    if (capture && capture->send) {
        Send *msg=capture->send;
        if (!capture->offset || peak>msg->peak) msg->peak=peak;
        msg->bias=ctx->parameters[1];
    }
}
