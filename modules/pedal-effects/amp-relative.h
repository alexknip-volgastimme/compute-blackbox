// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Relative tone shaping. Fixed poles, bounded interaction, zero deltas at 50.
INL float relative_tone(Amp *s, float x)
{
    const float *m = s->mix;
    float unused;
    x += m[0]*low(x,&s->bass,.010364f);
    x += m[1]*eq_integrate(&s->middle,x,.042569f,.93838f,.039945f,&unused)*1.5f;
    x += m[2]*(x-low(x,&s->treble,.10048f));
    return x;
}

INL float feedback_tone(Amp *s, float x)
{
    const float *m = s->mix;
    float unused;
    x += m[3]*(x-low(x,&s->presence,.18454f));
    x += m[4]*eq_integrate(&s->depth,x,.006218f,.9944f,.006183f,&unused)*.9f;
    return x;
}

INL float amount(float x) { return x*(.8f+.24f*x); }

INL void relative_setup(Amp *s,const uint8_t *v,int reference)
{
    float b = (v[BASS]-50)*.02f, m = (v[MIDDLE]-50)*.02f;
    float t = (v[TREBLE]-50)*.02f;
    s->mix[0] = amount(b*(1-.18f*m)-.06f*m);
    s->mix[1] = amount(m*(1-.10f*t)-.09f*b-.07f*t);
    s->mix[2] = amount(t*(1-.12f*m)-.05f*b);
    s->mix[3] = amount((v[PRESENCE]-reference)*.017f);
    s->mix[4] = amount((v[RESONANCE]-50)*.022f);
}
