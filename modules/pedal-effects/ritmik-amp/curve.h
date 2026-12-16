// SPDX-License-Identifier: GPL-3.0-only
// Positive half of one odd triode curve, shared by all stages and voices.
// The ABI permits instruction immediates but no separate .rodata section.
// Slopes and exact areas under the linear segments are built once per instance.
typedef struct { float y, slope, area; } Segment;
typedef struct { float input, integral; } Adaa;

INLINE void init_curve(Segment *k)
{
    k[0].y=0.f; k[1].y=.48f; k[2].y=.76f; k[3].y=.90f;
    k[4].y=.96f; k[5].y=.985f; k[6].y=.995f; k[7].y=1.f;
    k[0].area=0.f;
    for (unsigned i=0; i<7; ++i) {
        k[i].slope=2.f*(k[i+1].y-k[i].y);
        k[i+1].area=k[i].area+.25f*(k[i].y+k[i+1].y);
    }
    k[7].slope=0.f;
}

INLINE const Segment *segment(const Segment *k, float x, float *offset)
{
    float a=__builtin_fabsf(x);
    unsigned i=a>=3.5f ? 7 : (unsigned)(2.f*a);
    *offset=a-.5f*(float)i;
    return &k[i];
}

INLINE float shape(const Segment *k, float x)
{
    float offset;
    const Segment *p=segment(k,x,&offset);
    float y=p->y+offset*p->slope;
    return x<0.f ? -y : y;
}

INLINE float adaa(const Segment *k, Adaa *s, float x)
{
    float offset;
    const Segment *p=segment(k,x,&offset);
    float integral=p->area+offset*(p->y+.5f*p->slope*offset);
    float dx=x-s->input;
    // Midpoint is exact within a segment and well conditioned near dx=0.
    float y=__builtin_fabsf(dx)<.002f ? shape(k,.5f*(x+s->input)) :
            (integral-s->integral)/dx;
    s->input=x;
    s->integral=integral;
    return y;
}
