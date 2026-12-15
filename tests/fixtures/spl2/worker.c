// SPDX-License-Identifier: GPL-3.0-only
#include "probe.h"

void llfx_tail(void *state,const LlfxTailJob *job)
{
    int32_t *count=state;
    const Send *msg=llfx_message(job);
    Reply *reply=llfx_reply(job);
    if (!job->begin) {
        if (job->reset) *count=0;
        reply->value=msg ? msg->peak+msg->bias : 0;
    }
    if (job->end==2) {
        if (job->input) reply->value+=job->input[1];
        reply->value*=job->parameters[0];
        reply->count=++*count;
    }
}
