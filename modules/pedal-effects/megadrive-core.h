// SPDX-License-Identifier: GPL-3.0-only
// Voltages in V, R in kohm, C in nF, time in us. Trapezoidal companion models.
#define INLINE static inline __attribute__((always_inline))
#ifndef RATE
#define RATE 96000
#endif
#define H (500000.f / RATE)
#define RAD (6.283185307f / RATE)

typedef struct {
    REAL buffer_hp, input_hp, coupling, atten, gain_inv, leg, c19_step, feedback, c20_step;
    REAL c10, loop_inv, saturation_inv, input_scale;
    REAL dist_leg, c21_step, rf, c12, dist_inv, dist_limit_inv;
    REAL boost_pos, boost_neg, dist_pos, dist_neg, second_pos, second_neg;
    REAL pair_gain, pair_pos, pair_neg, pair_high, pair_low, emitter, leak, skew;
    REAL post_hp, pass_gain, pass_memory, filter_step, source, pass_share;
    REAL tone_share, tone_g, treble_step, bottom_share, bottom_g, bass_step;
    REAL gyr_gain, gyr_step, eq_inv, fb_z, fb_coeff;
    REAL eq_pos, eq_neg, volume, output_hp, hf;
    REAL pos_delta, neg_delta, tone_delta, bass_delta, buf_pos, buf_neg;
} Coeff;

typedef struct {
    REAL buffer, input, c19, c20, c10, c11, c12, c21, upper, lower, dc;
    REAL pass, tone, bass, gyr, fb, output, previous;
} Memory;

INLINE REAL taper(unsigned pos, REAL lo, REAL a, REAL b, REAL c, REAL hi)
{
    if (pos < 25) return lo + (a-lo)*(.04f*pos);
    if (pos < 50) return a + (b-a)*(.04f*(pos-25));
    if (pos < 75) return b + (c-b)*(.04f*(pos-50));
    if (pos >= 100) return hi;
    return c + (hi-c)*(.04f*(pos-75));
}

INLINE void configure(Coeff *c, const unsigned char *p)
{
    REAL rf = taper(p[0],ZERO+1.f,D25,D50,D75,D100);
    REAL boost = taper(p[1],ZERO,B25,B50,B75,ZERO+1.f);
    REAL tone = taper(p[2],ZERO,T25,T50,T75,ZERO+1.f);
    REAL bottom = taper(p[3],ZERO,L25,L50,L75,ZERO+1.f);
    REAL level = taper(p[4],ZERO,V25,V50,V75,ZERO+1.f);

    c->buffer_hp = HP1*RAD;
    c->input_hp = HPIN*RAD;
    c->coupling = HP11*RAD;
    c->atten = .84848485f+ZERO;
    c->input_scale = QGAIN;
    // Finite open loop gain of Q11/Q12/Q7. Feedback voltage = out - gate12.
    c->gain_inv = 1.f/(1.f+OPEN);
    REAL r = BOOST_R*(1.f-boost);
    c->leg = 1.f/(2.2f+15.f*r/(15.f+r)+H/C19);
    c->c19_step = (2.f*H/C19)*c->leg;
    c->feedback = 1.f/(22.f+BOOST_R*boost+H/1000.f);
    c->c20_step = (2.f*H/1000.f)*c->feedback;
    c->c10 = C10/H;
    REAL g = .001f+c->feedback+c->c10;
    c->loop_inv = 1.f/(g+c->leg*c->gain_inv);
    c->saturation_inv = 1.f/(g+c->leg);
    c->boost_pos = QPOS;
    c->boost_neg = QNEG;
    c->dist_leg = 1.f/(1.f+H/C21);
    c->c21_step = (2.f*H/C21)*c->dist_leg;
    c->rf = 1.f/rf;
    c->c12 = C12/H;
    c->dist_inv = 1.f/(c->rf+c->c12);
    c->dist_limit_inv = 1.f/(c->rf+c->c12+c->dist_leg);
    c->dist_pos = DPOS;
    c->dist_neg = DNEG;
    c->second_pos = OPOS;
    c->second_neg = ONEG;
    c->pair_gain = PAIR;
    c->pair_pos = PPOS;
    c->pair_neg = PNEG;
    c->pair_high = HIGH;
    c->pair_low = LOW;
    c->emitter = POLE*RAD;
    c->leak = LEAK*RAD;
    c->skew = SKEW;
    c->post_hp = HP34*RAD;

    // Thevenin source at R70 including the loaded R69/R75/R73/C40 divider.
    REAL rc = 10.f+H/C40;
    REAL rp = 1.f/(1.f/22.f+1.f/10.f+1.f/rc);
    c->pass_gain = rp/22.f;
    c->pass_memory = rp/rc;
    c->filter_step = (2.f*H/C40)/rc;
    c->source = 56.f+rp;
    c->pass_share = 56.f/c->source;
    // IC1 inputs are at equal AC potential. Split each wiper current
    // between the input and feedback legs using the opposite resistance.
    c->tone_share = 1.f-tone;
    c->tone_g = 1.f/(10.f+TONE_R*tone*(1.f-tone)+H/C29);
    c->treble_step = 2.f*H/C29;
    REAL rb = 47.f+BOTTOM_R*bottom;
    c->bottom_share = BOTTOM_R*(1.f-bottom)/(47.f+BOTTOM_R);
    // Gyrator Z = R61 + (R62-R61)*s*tau/(1+s*tau), tau = R61*C30.
    c->gyr_step = 2.f*H/(H+3.3f*C30);
    c->gyr_gain = (100.f-3.3f)*(1.f-.5f*c->gyr_step);
    c->bottom_g = 1.f/(rb*c->bottom_share+H/C100+3.3f+c->gyr_gain);
    c->bass_step = 2.f*H/C100;
    c->eq_inv = 1.f/(1.f+c->source*(c->tone_g*c->tone_share+c->bottom_g*c->bottom_share));
    c->fb_z = 1.f/(1.f/56.f+C31/H);
    c->fb_coeff = c->fb_z*C31/H;
    // If IC1 clips, the two input nodes diverge. Solve the change of
    // both node voltages per volt of output shortfall, with C31 in circuit.
    REAL bridge = 1.f/TONE_R+1.f/(47.f+BOTTOM_R)
        - c->tone_g*tone*(1.f-tone)-c->bottom_g*c->bottom_share*(1.f-c->bottom_share);
    REAL link = bridge/(bridge+1.f/(c->source*c->eq_inv));
    REAL load = tone*c->tone_g+(1.f-c->bottom_share)*c->bottom_g;
    c->neg_delta = 1.f/(1.f+c->fb_z*(load+bridge*(1.f-link)));
    c->pos_delta = c->neg_delta*link;
    c->tone_delta = c->tone_g*(c->tone_share*c->pos_delta+tone*c->neg_delta);
    c->bass_delta = c->bottom_g*(c->bottom_share*c->pos_delta+(1.f-c->bottom_share)*c->neg_delta);
    c->buf_pos = OUTPOS;
    c->buf_neg = OUTNEG;
    c->eq_pos = EPOS;
    c->eq_neg = ENEG;
    c->volume = level*LEVEL;
    c->output_hp = HPOUT*RAD;
    c->hf = HF*(RATE/96000.f);
}

INLINE REAL boost_stage(Memory *m, const Coeff *c, REAL input)
{
    REAL source_ac = input-m->buffer;
    m->buffer += c->buffer_hp*source_ac;
    REAL ac = source_ac-m->input;
    m->input += c->input_hp*ac;
    REAL x = c->input_scale*ac;
    REAL hist = c->c10*m->c10+c->feedback*m->c20-c->leg*m->c19;
    REAL v = (hist+c->leg*(1.f-c->gain_inv)*x)*c->loop_inv;
    REAL q = LIMIT((x+v)*(1.f-c->gain_inv),-c->boost_neg,c->boost_pos);
    v = (hist+c->leg*q)*c->saturation_inv;
    m->c10 = 2.f*v-m->c10;
    m->c20 += c->c20_step*(v-m->c20);
    m->c19 += c->c19_step*(q-v-m->c19);

    return q;
}

INLINE REAL dist_stage(Memory *m, const Coeff *c, REAL q)
{
    REAL drive = c->atten*(q-m->c11);
    m->c11 += c->coupling*(q-m->c11);
    REAL history = c->c12*m->c12-c->dist_leg*m->c21;
    REAL demand = drive+(c->dist_leg*drive+history)*c->dist_inv;
    REAL d = LIMIT(demand,-c->dist_neg,c->dist_pos);
    // During overload the inverting input leaves virtual ground.
    REAL drop = (c->dist_leg*d+history)*c->dist_limit_inv;
    m->c12 = 2.f*drop-m->c12;
    m->c21 += c->c21_step*(d-drop-m->c21);
    return LIMIT(2.2f*d,-c->second_neg,c->second_pos);
}

INLINE REAL pair_stage(Memory *m, const Coeff *c, REAL second)
{
    // Sign includes both IC2 inversion and collector inversion. The two
    // emitter bypass capacitors see different cut-off and saturation currents.
    REAL u = c->pair_gain*second;
    REAL upper = LIMIT(u-m->upper,-c->pair_low,c->pair_pos);
    REAL lower = LIMIT(u-m->lower,-c->pair_neg,c->pair_high);
    m->upper += c->emitter*upper-c->leak*m->upper;
    m->lower += c->emitter*lower-c->leak*m->lower;
    REAL sum = .5f*(upper+lower)+c->skew*(upper-lower);
    REAL buffered = sum-m->dc;
    m->dc += c->post_hp*buffered;

    return buffered;
}

INLINE REAL tone_stage(Memory *m, const Coeff *c, REAL buffered)
{
    REAL source = c->pass_gain*buffered+c->pass_memory*m->pass;
    REAL bass_hist = m->bass-c->gyr_gain*m->gyr;
    REAL node = (source+c->source*(c->tone_share*c->tone_g*m->tone+
                c->bottom_share*c->bottom_g*bass_hist))*c->eq_inv;
    REAL treble = c->tone_g*(node-m->tone);
    REAL bass = c->bottom_g*(node-bass_hist);
    REAL feedback = c->fb_z*((1.f-c->tone_share)*treble+(1.f-c->bottom_share)*bass)
                    + c->fb_coeff*m->fb;
    REAL target = node+feedback;
    REAL eq = LIMIT(target,-c->eq_neg,c->eq_pos);
    REAL excess = eq-target;
    REAL plus = node;
    // The SIMD fitter evaluates the correction on all lanes.
#ifndef MD2_SIMD
    if (excess != 0.f)
#endif
    {
        plus += c->pos_delta*excess;
        treble += c->tone_delta*excess;
        bass += c->bass_delta*excess;
        feedback += (1.f-c->neg_delta)*excess;
    }
    m->pass += c->filter_step*(plus+c->pass_share*(source-plus)-m->pass);
    m->tone += c->treble_step*treble;
    m->bass += c->bass_step*bass;
    m->gyr += c->gyr_step*(bass-m->gyr);
    m->fb = 2.f*feedback-m->fb;
    REAL scaled = eq*c->volume;
    REAL out = LIMIT(scaled-m->output,-c->buf_neg,c->buf_pos);
    m->output += c->output_hp*out;
    REAL y = out+c->hf*(m->previous-out);
    m->previous = out;
    return y;
}

// Sample-at-a-time path for offline evaluation and parameter fitting.
INLINE REAL step(Memory *m, const Coeff *c, REAL input)
{
    REAL q = boost_stage(m, c, input);
    REAL second = dist_stage(m, c, q);
    REAL buffered = pair_stage(m, c, second);
    return tone_stage(m, c, buffered);
}
