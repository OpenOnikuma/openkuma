#define _GNU_SOURCE
#include "ok_dsp.h"
#include "ok_peq.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

float ok_db_to_lin(double db) { return (float)pow(10.0, db / 20.0); }

double ok_preamp_for_peak_db(double peq_peak_db, double margin_db)
{
    double p = peq_peak_db + margin_db;
    return p > 0.0 ? -p : 0.0;
}

/* ---- limiter ---- */

static float coef_for_ms(double fs, double ms)
{
    if (ms <= 0.0) return 0.0f;
    double n = fs * ms / 1000.0;
    return (float)(1.0 - exp(-1.0 / n));
}

void ok_limiter_init(struct ok_limiter *l, double fs, double threshold_db,
                     double ceiling_db, double attack_ms, double release_ms)
{
    memset(l, 0, sizeof(*l));
    l->threshold = (float)ok_db_to_lin(threshold_db);
    l->ceiling = (float)ok_db_to_lin(ceiling_db);
    l->attack_coef = coef_for_ms(fs, attack_ms);
    l->release_coef = coef_for_ms(fs, release_ms);
    l->gain = 1.0f;
}

float ok_limiter_process(struct ok_limiter *l, float x)
{
    float ax = fabsf(x);
    float need = (ax > l->threshold) ? l->threshold / ax : 1.0f;
    float c = (need < l->gain) ? l->attack_coef : l->release_coef;
    l->gain += (need - l->gain) * c;
    if (l->gain > 1.0f) l->gain = 1.0f;
    l->last_peak = ax;
    float y = x * l->gain;
    if (y > l->ceiling) y = l->ceiling;
    if (y < -l->ceiling) y = -l->ceiling;
    return y;
}

/* Linked stereo: one gain for both channels, so the image does not shift. */
float ok_limiter_stereo(struct ok_limiter *l, float l_in, float r_in, float *r_out)
{
    float al = fabsf(l_in), ar = fabsf(r_in);
    float peak = al > ar ? al : ar;
    float need = (peak > l->threshold) ? l->threshold / peak : 1.0f;
    float c = (need < l->gain) ? l->attack_coef : l->release_coef;
    l->gain += (need - l->gain) * c;
    if (l->gain > 1.0f) l->gain = 1.0f;
    float yl = l_in * l->gain, yr = r_in * l->gain;
    if (yl > l->ceiling) yl = l->ceiling;
    if (yl < -l->ceiling) yl = -l->ceiling;
    if (yr > l->ceiling) yr = l->ceiling;
    if (yr < -l->ceiling) yr = -l->ceiling;
    *r_out = yr;
    return yl;
}

/* ---- crossfeed (Bauer-style: delayed, low-passed opposite channel) ---- */

void ok_crossfeed_init(struct ok_crossfeed *c, double fs, double cutoff_hz,
                       double mix, double delay_ms)
{
    memset(c, 0, sizeof(*c));
    double rc = 1.0 / (2.0 * M_PI * cutoff_hz);
    double dt = 1.0 / fs;
    c->lp_coef = (float)(dt / (rc + dt));
    c->mix = (float)mix;
    int len = (int)(delay_ms * fs / 1000.0 + 0.5);
    if (len < 1) len = 1;
    if (len > (int)(sizeof(c->delay) / sizeof(c->delay[0]))) len = (int)(sizeof(c->delay) / sizeof(c->delay[0]));
    c->delay_len = len;
    c->delay_idx = 0;
}

void ok_crossfeed_process(struct ok_crossfeed *c, float *l, float *r)
{
    float in = 0.5f * (*l + *r);
    /* one-pole low-pass on the mono sum */
    c->lp_z += c->lp_coef * (in - c->lp_z);
    float delayed = c->delay[c->delay_idx];
    c->delay[c->delay_idx] = c->lp_z;
    if (++c->delay_idx >= c->delay_len) c->delay_idx = 0;

    /* cross-mix: each ear gets a little of the other side, delayed and
     * low-passed, which is what keeps bass centred without smearing highs. */
    float a = *l, b = *r;
    *l = a + c->mix * (delayed - a);
    *r = b + c->mix * (delayed - b);
}

/* ---- loudness ---- */

void ok_loudness_init(struct ok_loudness *ln, double max_low_db, double max_high_db)
{
    memset(ln, 0, sizeof(*ln));
    ln->max_low_db = (float)max_low_db;
    ln->max_high_db = (float)max_high_db;
    ln->volume = 1.0f;
}

void ok_loudness_set_volume(struct ok_loudness *ln, float volume)
{
    int i;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    ln->volume = volume;
    float k = (1.0f - volume) * (1.0f - volume);   /* fades out smoothly */
    ln->low_db = ln->max_low_db * k;
    ln->high_db = ln->max_high_db * k;

    ok_peq_init(&ln->pl, 48000.0);
    ok_peq_set_type(&ln->pl, 0, OK_IIR_LOW_SHELF);
    ok_peq_set_band(&ln->pl, 0, 120.0, ln->low_db, 0.7);
    ok_peq_set_type(&ln->pl, 1, OK_IIR_HIGH_SHELF);
    ok_peq_set_band(&ln->pl, 1, 9000.0, ln->high_db, 0.7);
    for (i = 2; i < OK_PEQ_BANDS; i++) ok_peq_set_band(&ln->pl, i, 1000.0, 0.0, 0.7);
    ok_peq_commit(&ln->pl);
    ln->pr = ln->pl;
    ok_peq_reset(&ln->pr);
    ln->designed = (ln->low_db >= 0.01f || ln->high_db >= 0.01f);
}

void ok_loudness_process(struct ok_loudness *ln, float *l, float *r, int n, double fs)
{
    int i;
    (void)fs;
    if (!ln->designed) return;
    for (i = 0; i < n; i++) {
        l[i] = (float)ok_peq_process(&ln->pl, l[i]);
        r[i] = (float)ok_peq_process(&ln->pr, r[i]);
    }
}
