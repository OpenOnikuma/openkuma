/* Target fitting: turn a desired response into 10 section gains.
 *
 * This is the part that makes "mathematically correct" mean something. The
 * procedure is a Gauss-Newton fit of the section gains to a sampled target,
 * followed by a *realised-response* check on the quantised coefficients. If
 * quantization moves the curve, the fit is redone against the realised curve
 * rather than the ideal one, which removes the systematic part of the error.
 */
#ifndef OK_FIT_H
#define OK_FIT_H

#include "ok_peq.h"

struct ok_peq_f32;   /* defined in ok_peq_f32.h */

#define OK_FIT_MAX_POINTS 128

struct ok_fit_target {
    double freq[OK_FIT_MAX_POINTS];
    double db[OK_FIT_MAX_POINTS];
    int n;
};

struct ok_fit_result {
    double max_err_db;    /* max |realised - target| after fitting */
    double rms_err_db;
    int iterations;
};

/* Fits band gains (types, frequencies and Q stay as configured).
 * Gains are clamped to +-12 dB; the fit reports what it actually achieved. */
enum ok_rc ok_peq_fit(struct ok_peq *p, const struct ok_fit_target *t,
                      int iterations, struct ok_fit_result *out);

/* Realised response of the float32 coefficients that ship to the DSP. */
double ok_peq_f32_response_db(const struct ok_peq_f32 *p, double fs, double freq_hz);

/* Convenience: build a Harman-like over-ear style target, sampled log-spaced
 * from 20 Hz to 20 kHz. Numbers are a shape, not a claim about this driver. */
void ok_fit_target_harman(struct ok_fit_target *t, int points);

#endif
