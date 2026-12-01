#define _GNU_SOURCE
#include "ok_fit.h"
#include "ok_peq_f32.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

double ok_peq_f32_response_db(const struct ok_peq_f32 *p, double fs, double freq_hz)
{
    double w = 2.0 * M_PI * freq_hz / fs;
    double cw = cos(w), sw = sin(w), c2 = cos(2.0 * w), s2 = sin(2.0 * w);
    double mag = 1.0;
    int i;
    for (i = 0; i < p->nbands; i++) {
        const struct ok_sec32 *s = &p->sec[i];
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

/* Solve A x = b in place, n x n, partial pivoting. */
static int solve(double A[OK_PEQ_BANDS][OK_PEQ_BANDS], double *b, int n)
{
    int i, j, k;
    for (i = 0; i < n; i++) {
        int piv = i;
        for (j = i + 1; j < n; j++)
            if (fabs(A[j][i]) > fabs(A[piv][i])) piv = j;
        if (fabs(A[piv][i]) < 1e-12) return -1;
        if (piv != i) {
            for (k = 0; k < n; k++) { double t = A[i][k]; A[i][k] = A[piv][k]; A[piv][k] = t; }
            double t = b[i]; b[i] = b[piv]; b[piv] = t;
        }
        for (j = i + 1; j < n; j++) {
            double f = A[j][i] / A[i][i];
            if (f == 0.0) continue;
            for (k = i; k < n; k++) A[j][k] -= f * A[i][k];
            b[j] -= f * b[i];
        }
    }
    for (i = n - 1; i >= 0; i--) {
        double s = b[i];
        for (j = i + 1; j < n; j++) s -= A[i][j] * b[j];
        b[i] = s / A[i][i];
    }
    return 0;
}

static void eval(struct ok_peq *p, const struct ok_fit_target *t, double *out)
{
    int i;
    for (i = 0; i < t->n; i++) out[i] = ok_peq_response_db(p, t->freq[i]);
}

/* Inner fit: Gauss-Newton on band gains against a given target. */
static enum ok_rc fit_inner(struct ok_peq *p, const struct ok_fit_target *t,
                            int iterations, double *best_max_out)
{
    int it, i, b;
    double resp[OK_FIT_MAX_POINTS];
    double J[OK_FIT_MAX_POINTS][OK_PEQ_BANDS];
    double A[OK_PEQ_BANDS][OK_PEQ_BANDS];
    double rhs[OK_PEQ_BANDS];
    double best_max = 1e9;
    double best_gain[OK_PEQ_BANDS];

    if (!p || !t || t->n < OK_PEQ_BANDS || t->n > OK_FIT_MAX_POINTS) return OK_E_INVAL;

    for (b = 0; b < OK_PEQ_BANDS; b++) best_gain[b] = p->band[b].gain_db;

    {
        double mx = 0.0;
        eval(p, t, resp);
        for (i = 0; i < t->n; i++) { double e = fabs(resp[i] - t->db[i]); if (e > mx) mx = e; }
        best_max = mx;
    }

    for (it = 0; it < iterations; it++) {
        eval(p, t, resp);

        /* Numeric Jacobian: d response / d band gain. */
        for (b = 0; b < OK_PEQ_BANDS; b++) {
            double saved = p->band[b].gain_db;
            p->band[b].gain_db = saved + 0.01;
            if (ok_peq_commit(p) != OK_OK) { p->band[b].gain_db = saved; return OK_E_INVAL; }
            for (i = 0; i < t->n; i++) {
                double r = ok_peq_response_db(p, t->freq[i]);
                J[i][b] = (r - resp[i]) / 0.01;
            }
            p->band[b].gain_db = saved;
        }
        if (ok_peq_commit(p) != OK_OK) return OK_E_INVAL;

        for (i = 0; i < OK_PEQ_BANDS; i++) {
            rhs[i] = 0.0;
            for (b = 0; b < OK_PEQ_BANDS; b++) A[i][b] = 0.0;
        }
        for (i = 0; i < t->n; i++) {
            double r = resp[i] - t->db[i];
            for (b = 0; b < OK_PEQ_BANDS; b++) {
                rhs[b] -= J[i][b] * r;
                for (int c = 0; c < OK_PEQ_BANDS; c++) A[b][c] += J[i][b] * J[i][c];
            }
        }
        /* Levenberg damping keeps the step sane where the basis is ill-conditioned. */
        for (b = 0; b < OK_PEQ_BANDS; b++) A[b][b] += 1e-3;
        if (solve(A, rhs, OK_PEQ_BANDS) != 0) break;

        for (b = 0; b < OK_PEQ_BANDS; b++) {
            double g = p->band[b].gain_db + rhs[b];
            if (g > 12.0) g = 12.0;
            if (g < -12.0) g = -12.0;
            p->band[b].gain_db = g;
        }
        if (ok_peq_commit(p) != OK_OK) return OK_E_INVAL;

        eval(p, t, resp);
        {
            double mx = 0.0;
            for (i = 0; i < t->n; i++) { double e = fabs(resp[i] - t->db[i]); if (e > mx) mx = e; }
            if (mx < best_max) {
                best_max = mx;
                for (b = 0; b < OK_PEQ_BANDS; b++) best_gain[b] = p->band[b].gain_db;
            } else if (mx > best_max * 1.5) {
                break;   /* diverging: keep the best we have */
            }
        }
    }

    for (b = 0; b < OK_PEQ_BANDS; b++) p->band[b].gain_db = best_gain[b];
    if (ok_peq_commit(p) != OK_OK) return OK_E_INVAL;
    *best_max_out = best_max;
    return OK_OK;
}

enum ok_rc ok_peq_fit(struct ok_peq *p, const struct ok_fit_target *t,
                      int iterations, struct ok_fit_result *out)
{
    struct ok_fit_target work = *t;
    struct ok_peq best = *p;
    double best_realised = 1e9;
    int outer, i;

    if (!p || !t || t->n < OK_PEQ_BANDS || t->n > OK_FIT_MAX_POINTS) return OK_E_INVAL;

    /* Outer loop: fit, quantise, measure the realised curve, then aim the next
     * fit at the error that quantisation actually introduced. This cancels the
     * systematic part instead of hiding it behind "float is close enough". */
    for (outer = 0; outer < 4; outer++) {
        double achieved;
        struct ok_peq_f32 f32;
        double worst = 0.0;

        if (fit_inner(p, &work, iterations, &achieved) != OK_OK) return OK_E_INVAL;
        if (ok_peq_f32_from_double(&f32, p->sec, OK_PEQ_BANDS) != OK_OK) return OK_E_INVAL;

        for (i = 0; i < t->n; i++) {
            double real = ok_peq_f32_response_db(&f32, p->fs, t->freq[i]);
            double err = real - t->db[i];
            if (fabs(err) > worst) worst = fabs(err);
            /* pre-compensate: next target is shifted by the realised error */
            work.db[i] += (t->db[i] - real) * 0.9;
        }
        if (worst < best_realised) {
            best_realised = worst;
            best = *p;
        }
        if (worst < 0.002) break;
    }

    *p = best;
    if (ok_peq_commit(p) != OK_OK) return OK_E_INVAL;

    {
        struct ok_peq_f32 f32;
        double sum = 0.0;
        if (ok_peq_f32_from_double(&f32, p->sec, OK_PEQ_BANDS) != OK_OK) return OK_E_INVAL;
        out->max_err_db = 0.0;
        for (i = 0; i < t->n; i++) {
            double e = ok_peq_f32_response_db(&f32, p->fs, t->freq[i]) - t->db[i];
            sum += e * e;
            if (fabs(e) > out->max_err_db) out->max_err_db = fabs(e);
        }
        out->rms_err_db = sqrt(sum / t->n);
        out->iterations = iterations * 4;
    }
    return OK_OK;
}

void ok_fit_target_harman(struct ok_fit_target *t, int points)
{
    int i;
    if (points > OK_FIT_MAX_POINTS) points = OK_FIT_MAX_POINTS;
    if (points < OK_PEQ_BANDS) points = OK_PEQ_BANDS;
    t->n = points;

    for (i = 0; i < points; i++) {
        double x = (double)i / (points - 1);
        double f = 20.0 * pow(1000.0, x);
        /* Shape: +6 dB at 50 Hz falling to 0 at 200 Hz, flat mids,
         * -2 dB dip near 3 kHz, +1 dB at 10 kHz. Smooth on purpose. */
        double db;
        if (f < 200.0) {
            double k = log(200.0 / f) / log(200.0 / 20.0);
            db = 6.0 * k;
        } else if (f < 1000.0) {
            db = 0.0;
        } else if (f < 3000.0) {
            db = -2.0 * log(f / 1000.0) / log(3.0);
        } else if (f < 10000.0) {
            db = -2.0 + 3.0 * log(f / 3000.0) / log(10000.0 / 3000.0);
        } else {
            db = 1.0;
        }
        t->freq[i] = f;
        t->db[i] = db;
    }
}
