#include "ok_peq.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void ok_peq_init(struct ok_peq *p, double sample_rate)
{
    int i;
    p->fs = sample_rate > 0 ? sample_rate : 48000.0;
    p->nbands = OK_PEQ_BANDS;
    for (i = 0; i < OK_PEQ_BANDS; i++) p->z1[i] = p->z2[i] = 0.0;
    for (i = 0; i < OK_PEQ_BANDS; i++) {
        /* Octave-spaced defaults: 31 Hz .. 16 kHz. */
        static const double f[OK_PEQ_BANDS] = {
            31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, 16000
        };
        p->band[i].freq_hz = f[i];
        p->band[i].gain_db = 0.0;
        p->band[i].q = 1.0;
        p->band[i].type = OK_IIR_PEAK;
        p->sec[i].b0 = 1.0;
        p->sec[i].b1 = p->sec[i].b2 = p->sec[i].a1 = p->sec[i].a2 = 0.0;
    }
}

enum ok_rc ok_peq_set_band(struct ok_peq *p, int idx, double freq_hz, double gain_db, double q)
{
    if (idx < 0 || idx >= OK_PEQ_BANDS) return OK_E_INVAL;
    if (!(freq_hz > 0.0) || freq_hz >= p->fs * 0.5) return OK_E_INVAL;
    if (!(q > 0.0) || q > 20.0) return OK_E_INVAL;
    if (gain_db < -24.0 || gain_db > 24.0) return OK_E_INVAL;
    p->band[idx].freq_hz = freq_hz;
    p->band[idx].gain_db = gain_db;
    p->band[idx].q = q;
    return OK_OK;
}

static int biquad_peaking(struct ok_biquad *s, double fs, double f0, double gain_db, double q);

enum ok_rc ok_peq_set_type(struct ok_peq *p, int idx, enum ok_iir_type type)
{
    if (idx < 0 || idx >= OK_PEQ_BANDS) return OK_E_INVAL;
    if (type > OK_IIR_LOW_PASS) return OK_E_INVAL;
    p->band[idx].type = type;
    return OK_OK;
}

static int biquad_shelf(struct ok_biquad *s, double fs, double f0, double gain_db, int high)
{
    double A = powf(10.0, gain_db / 40.0);
    double w0 = 2.0 * M_PI * f0 / fs;
    double cw = cosf(w0), sw = sinf(w0);
    double beta = 2.0 * sqrtf(A) * (sw / 2.0) * sqrtf(2.0);
    double a0, b0, b1, b2, a1, a2;

    if (!high) {
        b0 = A * ((A + 1) - (A - 1) * cw + beta);
        b1 = 2 * A * ((A - 1) - (A + 1) * cw);
        b2 = A * ((A + 1) - (A - 1) * cw - beta);
        a0 = (A + 1) + (A - 1) * cw + beta;
        a1 = -2 * ((A - 1) + (A + 1) * cw);
        a2 = (A + 1) + (A - 1) * cw - beta;
    } else {
        b0 = A * ((A + 1) + (A - 1) * cw + beta);
        b1 = -2 * A * ((A - 1) + (A + 1) * cw);
        b2 = A * ((A + 1) + (A - 1) * cw - beta);
        a0 = (A + 1) - (A - 1) * cw + beta;
        a1 = 2 * ((A - 1) - (A + 1) * cw);
        a2 = (A + 1) - (A - 1) * cw - beta;
    }
    if (fabs(a0) < 1e-12) return -1;
    s->b0 = b0 / a0; s->b1 = b1 / a0; s->b2 = b2 / a0;
    s->a1 = a1 / a0; s->a2 = a2 / a0;
    return 0;
}

static int biquad_pass(struct ok_biquad *s, double fs, double f0, double q, int high)
{
    double w0 = 2.0 * M_PI * f0 / fs;
    double cw = cosf(w0), sw = sinf(w0);
    double alpha = sw / (2.0 * q);
    double a0 = 1.0 + alpha;
    if (high) {
        s->b0 = (1.0 + cw) / 2.0 / a0;
        s->b1 = -(1.0 + cw) / a0;
        s->b2 = (1.0 + cw) / 2.0 / a0;
    } else {
        s->b0 = (1.0 - cw) / 2.0 / a0;
        s->b1 = (1.0 - cw) / a0;
        s->b2 = (1.0 - cw) / 2.0 / a0;
    }
    s->a1 = -2.0 * cw / a0;
    s->a2 = (1.0 - alpha) / a0;
    return 0;
}

static int biquad_design(struct ok_biquad *s, double fs, const struct ok_peq_band *b)
{
    switch (b->type) {
    case OK_IIR_PEAK:       return biquad_peaking(s, fs, b->freq_hz, b->gain_db, b->q);
    case OK_IIR_LOW_SHELF:  return biquad_shelf(s, fs, b->freq_hz, b->gain_db, 0);
    case OK_IIR_HIGH_SHELF: return biquad_shelf(s, fs, b->freq_hz, b->gain_db, 1);
    case OK_IIR_HIGH_PASS:  return biquad_pass(s, fs, b->freq_hz, b->q, 1);
    case OK_IIR_LOW_PASS:   return biquad_pass(s, fs, b->freq_hz, b->q, 0);
    }
    return -1;
}

static int biquad_peaking(struct ok_biquad *s, double fs, double f0, double gain_db, double q)
{
    double A = powf(10.0, gain_db / 40.0);
    double w0 = 2.0 * M_PI * f0 / fs;
    double cw = cosf(w0), sw = sinf(w0);
    double alpha = sw / (2.0 * q);
    double a0 = 1.0 + alpha / A;

    s->b0 = (1.0 + alpha * A) / a0;
    s->b1 = (-2.0 * cw) / a0;
    s->b2 = (1.0 - alpha * A) / a0;
    s->a1 = (-2.0 * cw) / a0;
    s->a2 = (1.0 - alpha / A) / a0;

    /* Stability: poles strictly inside the unit circle. */
    double disc = s->a1 * s->a1 - 4.0 * s->a2;
    if (disc < 0.0) {
        double r = sqrtf(-disc) / 2.0;
        double mag2 = s->a2 * s->a2;            /* |z|^2 for complex pair */
        (void)r;
        if (mag2 >= 1.0) return -1;
    } else {
        double r1 = (-s->a1 + sqrtf(disc)) / 2.0;
        double r2 = (-s->a1 - sqrtf(disc)) / 2.0;
        if (fabs(r1) >= 1.0 || fabs(r2) >= 1.0) return -1;
    }
    return 0;
}

enum ok_rc ok_peq_commit(struct ok_peq *p)
{
    int i;
    for (i = 0; i < OK_PEQ_BANDS; i++) {
        if (biquad_design(&p->sec[i], p->fs, &p->band[i]) != 0)
            return OK_E_INVAL;
    }
    return OK_OK;
}

void ok_peq_reset(struct ok_peq *p)
{
    int i;
    for (i = 0; i < OK_PEQ_BANDS; i++) p->z1[i] = p->z2[i] = 0.0;
}

double ok_peq_process(struct ok_peq *p, double x)
{
    int i;
    double y = x;
    for (i = 0; i < OK_PEQ_BANDS; i++) {
        struct ok_biquad *s = &p->sec[i];
        double out = s->b0 * y + p->z1[i];
        p->z1[i] = s->b1 * y - s->a1 * out + p->z2[i];
        p->z2[i] = s->b2 * y - s->a2 * out;
        y = out;
    }
    return y;
}

double ok_peq_response_db(struct ok_peq *p, double freq_hz)
{
    double w = 2.0 * M_PI * freq_hz / p->fs;
    double cw = cosf(w), sw = sinf(w);
    double c2 = cosf(2.0 * w), s2 = sinf(2.0 * w);
    double mag = 1.0;
    int i;

    for (i = 0; i < OK_PEQ_BANDS; i++) {
        struct ok_biquad *s = &p->sec[i];
        double nr = s->b0 + s->b1 * cw + s->b2 * c2;
        double ni = -(s->b1 * sw + s->b2 * s2);
        double dr = 1.0 + s->a1 * cw + s->a2 * c2;
        double di = -(s->a1 * sw + s->a2 * s2);
        double den = dr * dr + di * di;
        if (den < 1e-30) return -999.0;
        mag *= sqrtf((nr * nr + ni * ni) / den);
    }
    return 20.0 * log10(mag > 1e-12 ? mag : 1e-12);
}

double ok_peq_peak_db(struct ok_peq *p)
{
    double peak = -120.0;
    int i;
    for (i = 0; i <= 200; i++) {
        double f = 20.0 * powf(1000.0, i / 200.0);
        double v = ok_peq_response_db(p, f);
        if (v > peak) peak = v;
    }
    return peak;
}

void ok_peq_preset_flat(struct ok_peq *p)
{
    int i;
    for (i = 0; i < OK_PEQ_BANDS; i++) p->band[i].gain_db = 0.0;
    ok_peq_commit(p);
}

/* Harman-ish in-ear target as a cascade of broad shelves/peaks. Not a claim
 * of correctness for this driver: a starting point that a per-unit
 * measurement then corrects. */
void ok_peq_preset_harman(struct ok_peq *p)
{
    static const double g[OK_PEQ_BANDS] = { 3.0, 2.0, 0.5, -1.0, -0.5, 0.0, 0.5, 1.0, 1.5, 0.5 };
    int i;
    ok_peq_init(p, p->fs);
    for (i = 0; i < OK_PEQ_BANDS; i++) p->band[i].gain_db = g[i];
    ok_peq_commit(p);
}

/* Game preset: lift the sub and the 2-5 kHz cue band, cut 200-400 Hz mud. */
void ok_peq_preset_game(struct ok_peq *p)
{
    static const double g[OK_PEQ_BANDS] = { 5.0, 3.5, -0.5, -2.5, -1.5, 0.5, 2.0, 2.5, 1.0, -1.0 };
    int i;
    ok_peq_init(p, p->fs);
    for (i = 0; i < OK_PEQ_BANDS; i++) p->band[i].gain_db = g[i];
    ok_peq_commit(p);
}
