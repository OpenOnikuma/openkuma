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
    for (i = 0; i < OK_PEQ_BANDS; i++) {
        /* Octave-spaced defaults: 31 Hz .. 16 kHz. */
        static const double f[OK_PEQ_BANDS] = {
            31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, 16000
        };
        p->band[i].freq_hz = f[i];
        p->band[i].gain_db = 0.0;
        p->band[i].q = 1.0;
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

static int biquad_peaking(struct ok_biquad *s, double fs, double f0, double gain_db, double q)
{
    double A = pow(10.0, gain_db / 40.0);
    double w0 = 2.0 * M_PI * f0 / fs;
    double cw = cos(w0), sw = sin(w0);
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
        double r = sqrt(-disc) / 2.0;
        double mag2 = s->a2 * s->a2;            /* |z|^2 for complex pair */
        (void)r;
        if (mag2 >= 1.0) return -1;
    } else {
        double r1 = (-s->a1 + sqrt(disc)) / 2.0;
        double r2 = (-s->a1 - sqrt(disc)) / 2.0;
        if (fabs(r1) >= 1.0 || fabs(r2) >= 1.0) return -1;
    }
    return 0;
}

enum ok_rc ok_peq_commit(struct ok_peq *p)
{
    int i;
    for (i = 0; i < OK_PEQ_BANDS; i++) {
        if (biquad_peaking(&p->sec[i], p->fs, p->band[i].freq_hz,
                           p->band[i].gain_db, p->band[i].q) != 0)
            return OK_E_INVAL;
    }
    return OK_OK;
}

double ok_peq_process(struct ok_peq *p, double x)
{
    /* Caller-owned history lives in the two static arrays below on the DSP;
     * here we keep it in a small internal state so the host test can drive
     * the same code path. */
    static double z1[OK_PEQ_BANDS], z2[OK_PEQ_BANDS];
    int i;
    double y = x;
    for (i = 0; i < OK_PEQ_BANDS; i++) {
        struct ok_biquad *s = &p->sec[i];
        double out = s->b0 * y + z1[i];
        z1[i] = s->b1 * y - s->a1 * out + z2[i];
        z2[i] = s->b2 * y - s->a2 * out;
        y = out;
    }
    return y;
}

double ok_peq_response_db(struct ok_peq *p, double freq_hz)
{
    double w = 2.0 * M_PI * freq_hz / p->fs;
    double cw = cos(w), sw = sin(w);
    double c2 = cos(2.0 * w), s2 = sin(2.0 * w);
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
        mag *= sqrt((nr * nr + ni * ni) / den);
    }
    return 20.0 * log10(mag > 1e-12 ? mag : 1e-12);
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
