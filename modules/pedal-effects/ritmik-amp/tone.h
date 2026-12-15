// SPDX-License-Identifier: GPL-3.0-only
// Passive TMB: solve the three capacitor loop currents with trapezoidal
// companions. Resistance in kOhm, capacitance in uF. The treble wiper
// sees a 1M recovery input. No near-unit third-order IIR poles.
typedef struct { float update[3][3], output[3]; } Passive;
typedef struct { float b0, b1, b2, a1, a2; } Baxandall;
typedef union { Passive passive; Baxandall bax; } Stack;
typedef struct { float z1, z2; } BellMemory;
typedef struct { float pole[3]; BellMemory mid; } ToneMemory;
#define BOOST_G (.05109528f/RITMIK_RATE_FACTOR)
#define LOAD_G (.00687234f/RITMIK_RATE_FACTOR)
#define LOAD_DAMPING .95238095f
#define LOAD_H (1.f/(1.f+LOAD_G*(LOAD_G+LOAD_DAMPING)))

INLINE float bell_band(BellMemory *s, float x, float g, float h)
{
    float band=h*(s->z1+g*(x-s->z2));
    float low=s->z2+g*band;
    s->z1=2.f*band-s->z1;
    s->z2=2.f*low-s->z2;
    return band;
}

INLINE void configure_passive(Passive *k, unsigned model, float bass, float mid, float treble)
{
    const float rt=250.f, blt=96.f*RITMIK_RATE_FACTOR;
    float load=model==ULTRA ? 500.f : 1000.f;
    float rb=1000.f*bass*bass*bass;
    float rm=(model==CLEAN ? 10.f : 25.f)*mid;
    if (model==BREAKUP) rb+=25.f-rm; // 5F6-A mid wiper feeds C3.
    float slope = model==0 ? 100.f : model==1 ? 56.f : model==2 ? 39.f : 47.f;
    float source = model==BREAKUP || model==LEAD ? 1.3f : 38.f;
    float z1 = 1.f/(blt*(model<2 ? .000250f : model==ULTRA ? .001470f : .000470f));
    float z2 = model==0 ? 1.f/(blt*.1f) : model==1 ? 1.f/(blt*.020f) :
               model==CRUNCH ? 1.f/(blt*.047f) : 1.f/(blt*.022f);
    float z3 = model==0 ? 1.f/(blt*.047f) : model==1 ? 1.f/(blt*.020f) : 1.f/(blt*.022f);
    if (model==ULTRA) {
        // The mid cap sees the wiper of a 50k pot shunted by 47k.
        // Convert the two pot segments and the shunt from delta to wye.
        float low=50.f*mid, high=50.f-low;
        rm=47.f*low/97.f;
        rb+=47.f*high/97.f;
        z3+=high*low/97.f;
    }

    // Eliminate the resistive load current at the wiper (Schur complement),
    // then factor the symmetric loop resistance matrix once per knob edit.
    float w1=rm+rb+treble*rt, w2=rm+rb, w3=rm, inv_load=1.f/(load+w1);
    float common=rm+source;
    float d1=rt+z1+rb+common-w1*w1*inv_load;
    float m21=rb+common-w2*w1*inv_load, m31=common-w3*w1*inv_load;
    float m32=slope+common-w3*w2*inv_load;
    float l21=m21/d1, l31=m31/d1;
    float d2=z2+slope+rb+common-w2*w2*inv_load-l21*m21;
    float l32=(m32-l31*m21)/d2;
    float d3=z3+slope+common-w3*w3*inv_load-l31*m31-l32*l32*d2;
    float u = l21*l32-l31;
    float c33 = 1.f/d3, c23 = -l32*c33, c13 = u*c33;
    float c22 = 1.f/d2-l32*c23, c12 = -l21/d2-l32*c13;
    float c11 = 1.f/d1+l21*l21/d2+u*c13;
    float divider=load*inv_load;
    k->output[0] = divider*(w1*c11+w2*c12+w3*c13);
    k->output[1] = divider*(w1*c12+w2*c22+w3*c23);
    k->output[2] = divider*(w1*c13+w2*c23+w3*c33);
    k->update[0][0]=2*z1*c11; k->update[0][1]=2*z1*c12; k->update[0][2]=2*z1*c13;
    k->update[1][0]=2*z2*c12; k->update[1][1]=2*z2*c22; k->update[1][2]=2*z2*c23;
    k->update[2][0]=2*z3*c13; k->update[2][1]=2*z3*c23; k->update[2][2]=2*z3*c33;
}

INLINE float passive_sample(const Passive *k, ToneMemory *s, float x)
{
    float a=x-s->pole[0], b=x-s->pole[1], c=x-s->pole[2];
    for (unsigned i=0; i<3; ++i)
        s->pole[i] += k->update[i][0]*a+k->update[i][1]*b+k->update[i][2]*c;
    return k->output[0]*a+k->output[1]*b+k->output[2]*c;
}

// Single-bass-cap active Baxandall. Ideal driver and op amp. Bass pot
// ends each see 22k, wiper sees 22k to virtual earth, 47nF across pot.
// Treble ends see 10k; the wiper feeds virtual earth through 560pF.
// Equate input/feedback currents, correct the inversion, then apply BLT.
INLINE void configure_bax(Baxandall *k, float bass, float treble)
{
    const float r=22.f, pot=100.f;
    const float cb=96.f*RITMIK_RATE_FACTOR*.047f, ct=96.f*RITMIK_RATE_FACTOR*.000560f;
    float b=pot*bass, a=pot-b, tf=10.f+pot*treble, ti=120.f-tf;
    float db0=(r+a)*(r+b)+r*(2*r+pot);
    float db1=cb*(3*pot*r*r+2*r*a*b);
    float cross=ct*ti*tf, common=cb*pot*r;
    float n0=(r+b)*120.f, d0=(r+a)*120.f;
    float n1=120.f*common+(r+b)*cross+ct*tf*db0;
    float d1=120.f*common+(r+a)*cross+ct*ti*db0;
    float n2=common*cross+ct*tf*db1, d2=common*cross+ct*ti*db1;
    float inv=1.f/(d0+d1+d2);
    k->b0=(n0+n1+n2)*inv; k->b1=2*(n0-n2)*inv; k->b2=(n0-n1+n2)*inv;
    k->a1=2*(d0-d2)*inv; k->a2=(d0-d1+d2)*inv;
}

INLINE float stomp_sample(const Baxandall *k, ToneMemory *s, float x, float mid)
{
    float y=k->b0*x+s->pole[0];
    s->pole[0]=k->b1*x-k->a1*y+s->pole[1];
    s->pole[1]=k->b2*x-k->a2*y;
    // Trapezoidal state-variable bell, 750 Hz, Q = 0.8.
    const float g=.04912685f/RITMIK_RATE_FACTOR, damping=1.25f;
    const float h=1.f/(1.f+g*(g+damping));
    return y+mid*bell_band(&s->mid,y,g,h);
}
