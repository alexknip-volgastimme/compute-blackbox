// SPDX-License-Identifier: GPL-3.0-only
// Test-only access to the actual section, control state and control-rate integrator.
#include "../modules/pedal-effects/optical-vibe.c"

void observe(const Vibe *v, float *out)
{
    out[0]=(float)(v->phase>>8)*(1.f/16777216.f); out[1]=v->hz; out[2]=v->gesture.selected;
    out[3]=v->right_active; out[4]=v->stereo_mix;
    for(unsigned i=0;i<4;i++) out[5+i]=v->left.cells[i].pole;
}

void stage_impulse(unsigned n,float exposure,float *out,unsigned frames)
{
    Path p={0};
    Cell *c=p.cells+n;
    // At initialization the lamp power equals the specified exposure.
    shine(&p,0.f,exposure,0.f,1);
    for(unsigned i=0;i<frames;++i) {
        float x=i==0;
        if(n==0) out[i]=section(c,x,15.e-9f,1.01f,1.11f);
        if(n==1) out[i]=section(c,x,220.e-9f,.98f,1.09f);
        if(n==2) out[i]=section(c,x,470.e-12f,.97f,1.10f);
        if(n==3) out[i]=section(c,x,4.7e-9f,.95f,1.09f);
    }
}

// Laboratory oscillator settings between encoder detents. Retain the production
// phase accumulation, optical integrator, coefficient updates and complete signal path.
void research_frequency(Vibe *v,float hz) { v->hz=v->target=hz; v->ramp_left=0; v->phase_step=(uint32_t)(hz*(4294967296.f/48000.f)+.5f); }
