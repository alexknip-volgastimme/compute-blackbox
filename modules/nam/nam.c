// SPDX-License-Identifier: GPL-3.0-only
#include "llfx.h"
#include "volume.h"
#include "post_eq.h"

// The editor places a 32-byte geometry header and the packed models immediately
// before this position-independent entry. The local call saves its PC (origin+6).
__asm__(".text\n.balign 4\n.local nam_origin\nnam_origin:\n"
        "r2 = rets\ncall .Lnam_pc\n.Lnam_pc:\nr0 = rets\nr0 += -6\nrets = r2\nrts\n");
extern const uint8_t *nam_origin(void);
#include "kernels.inc"

enum { QUANTUM=8, LAYERS=23, MODEL_WORDS=1872 };
typedef struct {
    const int32_t *weights, *const *taps;
    const int32_t *input;
    int32_t *result;
} Dot;
typedef struct {
    const int32_t *z, *x;
    int32_t *sum, *out;
    const int32_t *residual;
} Post;
_Static_assert(sizeof(Dot)==16 && sizeof(Post)==20,"PI32 kernel argument layout");
extern void pxn_rdm6_asm(Dot *), pxn_rdm15_asm(Dot *), pxn_rdl16_asm(Dot *);
extern void pxn_first6_asm(const int32_t *, const int32_t *, const int32_t *, int32_t *);
extern void pxn_post5_asm(const Post *);

// Layer hand-off adapted from EttoreBox v40.5 pxn_lp_a/pxn_lp_b.
// The boundary layer writes q instead of touching the next core's ring.

typedef struct {
    int32_t input[QUANTUM], z[3*QUANTUM], sum[3*QUANTUM], q[3*QUANTUM];
    unsigned age;
    int32_t *storage;
    const int32_t *weights;
} Job;
typedef struct {
    // Sum of round_up((k-1)*dilation + 8, 8) over 23 layers and head.
    // Per ring: 8 permanent zeros, aligned history, 7 guard frames.
    int32_t history[3*(6624+(LAYERS+1)*(2*QUANTUM-1))];
    Job job[2];
    uint16_t pos[LAYERS+1], age;
    uint8_t selected;
    LlfxVolume in_gain, out_gain;
    NamEq eq;
} Nam;

// The tail is mirrored for contiguous 8-frame reads. The suffix also
// copies its boundary packet here. Copy one three-channel frame per step.
static inline void copy_frames(int32_t *dst, const int32_t *src, unsigned n)
{
    do {
        dst[0]=src[0]; dst[1]=src[1]; dst[2]=src[2];
        dst+=3; src+=3;
    } while (--n);
}

static inline int32_t nam_clip(float y)
{
    return y>=8388607.f ? 8388607 : y<=-8388608.f ? -8388608 : (int32_t)y;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Nam *s = state;
    const uint8_t *geometry = nam_origin()-32;
    const unsigned model=p[0], bank=p[3], split=p[4], suffix=p[5];
    if (model>=geometry[24] || frames!=QUANTUM || bank>1 || !split || split>=LAYERS) return;
    Job *job=&s->job[bank];
    const int32_t *w;
    int32_t *storage, *x;
    if (!suffix) {
        if (p[6] || model!=s->selected) s->age=0;
        s->selected=model;
        job->age=s->age;
        if (s->age<1200) s->age+=frames;
        storage=s->history;
        x=storage+3*(QUANTUM+(job->age ? s->pos[0] : 0));
        w=(const int32_t *)geometry-MODEL_WORDS*(model+1);
        // Preserve the original lower half. Above unity, ramp to 8x
        // using the same 64-frame dezipper.
        unsigned trim=p[1];
        llfx_volume_set(&s->in_gain,trim<=50 ? trim : 50+7*(trim-50));
        for (unsigned f=0;f<frames;++f) {
            float gain=llfx_volume_tick(&s->in_gain);
            // PCM24 * 8 / 8 fits int32, but the factory skip sums do
            // not have 18 dB spare. Limit boosted Q20 before all taps.
            // Ease the ceiling down with the ramp, preserving 0..50.
            int32_t u=(int32_t)(llfx_mono(pcm+2*f)*(.125f*gain));
            if (gain>1.f) {
                int limit=gain>=1.125f ? 917504 : (int)((2.f-gain)*1048576.f);
                u=u>limit ? limit : u < -limit ? -limit : u;
            }
            job->input[f]=u;
            for (int c=0;c<3;++c) {
                job->sum[3*f+c]=0;
                x[3*f+c]=(int32_t)(((int64_t)u*w[c])>>24);
            }
        }
        w+=3;
    } else {
        storage=job->storage;
        w=job->weights;
        x=storage+3*(QUANTUM+(job->age ? s->pos[split] : 0));
        copy_frames(x,job->q,QUANTUM);
    }
    for (int l=suffix ? (int)split : 0; l<(suffix ? LAYERS+1 : (int)split); ++l) {
        int head=l==LAYERS;
        int k=head ? 16 : (l==14 || l==15 ? 15 : 6);
        int dilation=geometry[l], look=(k-1)*dilation;
        int len=(look+QUANTUM+7)&~7;
        // A quantum never straddles the write boundary. A delayed read
        // can cross by at most seven frames, and only after the first lap.
        int32_t *ring=storage+3*QUANTUM;
        const int age=job->age;
        int at=age ? s->pos[l] : 0, end=at+QUANTUM;
        int32_t *next=ring+3*(len+QUANTUM-1);
        if (!at && age) {
            copy_frames(ring+3*len,ring,QUANTUM-1);
        }
        s->pos[l]=end==len ? 0 : end;
        const int32_t *tap[16];
        if (age>=look) {
            tap[k-1]=x;
            int t=at;
            for (int i=k-2; i>=0; --i) {
                t-=dilation;
                if (t<0) t+=len;
                tap[i]=ring+3*t;
            }
        } else {
            // The first prefix has no preceding suffix to overlap. On a
            // model change in a running pipeline keep that overlap intact.
            // At reset these rows have only the current tap, mix and bias.
            if (!age && k==6 && dilation>=QUANTUM && (suffix || p[6])) {
                pxn_first6_asm(w,job->input,x,job->z);
                goto residual;
            }
            // Before the first lap, negative offsets read the zero guard
            // and then the beginning of this model, never stale history.
            for (int i=0,t=age-look; i<k; ++i,t+=dilation)
                tap[i]=ring+3*(t < -QUANTUM ? -QUANTUM : t);
        }
        Dot j={w,tap,job->input,job->z};
        if (head) {
            pxn_rdl16_asm(&j);
            w+=2+3*k;
        } else {
            if (k==6) pxn_rdm6_asm(&j);
            else pxn_rdm15_asm(&j);
residual:
            w+=3*(2+3*k);
            int32_t *out=(!suffix && l+1==(int)split) ? job->q : next+3*(QUANTUM+(job->age ? s->pos[l+1] : 0));
            if (l==LAYERS-1) {
                // Only the accumulated head feeds the output convolution.
                for (unsigned i=0; i<3*frames; ++i) {
                    int32_t z=job->z[i];
                    int32_t leak=(int32_t)(((int64_t)z*42949673)>>32);
                    int32_t a=z<leak ? leak : z;
                    out[i]=(uint32_t)job->sum[i]+(uint32_t)a;
                }
            } else {
                Post post={job->z,x,job->sum,out,w};
                pxn_post5_asm(&post);
            }
            w+=12;
            x=out;
        }
        storage=next;
    }
    if (!suffix) { job->storage=storage; job->weights=w; return; }
    llfx_volume_set(&s->out_gain,p[2]);
    union {int32_t word; float scale;} scale={*w};
    int eq=p[7]!=EQ_NEUTRAL || p[8]!=EQ_NEUTRAL || p[9]!=EQ_NEUTRAL ||
        s->eq.active;
    if (eq) {
        for (unsigned f=0;f<frames;++f) {
            float x=(float)job->z[3*f];
            __builtin_memcpy(job->z+3*f,&x,4);
        }
        nam_eq(&s->eq,p+7,job->z,!job->age);
        for (unsigned f=0; f<frames; ++f) {
            float x;
            __builtin_memcpy(&x,job->z+3*f,4);
            pcm[2*f]=pcm[2*f+1]=nam_clip((x*(8.f*llfx_volume_tick(&s->out_gain)))*scale.scale);
        }
        return;
    }
    for (unsigned f=0; f<frames; ++f) {
        float x=(float)job->z[3*f];
        float y=(x*(8.f*llfx_volume_tick(&s->out_gain)))*scale.scale;
        pcm[2*f]=pcm[2*f+1]=nam_clip(y);
    }
}
_Static_assert(sizeof(Nam)==84708, "LLFX state reservation");
