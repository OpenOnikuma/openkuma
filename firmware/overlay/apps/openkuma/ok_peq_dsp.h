/* High-accuracy biquad path: transposed direct form II with 64-bit state.
 *
 * Why not plain double on the DSP:
 *   pi32v2 has a single-precision FPU, so double means soft-float: measured
 *   ~25 ns/sample on the host becomes hundreds of ns on target.
 * Why not the int32 direct-form I path:
 *   measured +0.071 dB error at 50 Hz, because DF1 keeps state at signal
 *   amplitude and the low-frequency increment falls below int32 resolution.
 *
 * DF2T keeps the *integrated* state in 64 bits instead of the signal, which is
 * the numerically strong form: low-frequency resolution is preserved without
 * paying for double arithmetic in the audio interrupt.
 */
#ifndef OK_PEQ_DSP_H
#define OK_PEQ_DSP_H

#include "ok_types.h"
#include <stdint.h>

#define OK_DSP_SHIFT 30
#define OK_DSP_ONE   ((int64_t)1 << OK_DSP_SHIFT)

struct ok_sec64 {
    int64_t b0, b1, b2, a1, a2;   /* Q30 */
};

struct ok_st64 {
    int64_t z1, z2;               /* Q30, integrated state */
};

struct ok_peq_dsp {
    struct ok_sec64 sec[10];
    struct ok_st64 st[10];
    int nbands;
};

struct ok_biquad;

enum ok_rc ok_peq_dsp_from_double(struct ok_peq_dsp *d, const struct ok_biquad *sec, int n);
void ok_peq_dsp_reset(struct ok_peq_dsp *d);

static inline int32_t ok_peq_dsp_process(struct ok_peq_dsp *d, int32_t x)
{
    int i;
    int32_t y = x;

    for (i = 0; i < d->nbands; i++) {
        const struct ok_sec64 *s = &d->sec[i];
        struct ok_st64 *z = &d->st[i];

        int64_t acc = (int64_t)s->b0 * y + z->z1;
        /* Round half away from zero. Truncating a right shift here biases the
         * output by ~1 LSB per stage; ten stages turned that into 42 dB SNR
         * in the emulator (measured), rounding removes it. */
        int64_t out = (acc >= 0) ? ((acc + (int64_t)(1 << (OK_DSP_SHIFT - 1))) >> OK_DSP_SHIFT)
                                 : -(((-acc) + (int64_t)(1 << (OK_DSP_SHIFT - 1))) >> OK_DSP_SHIFT);

        if (out > 2147483647LL) out = 2147483647LL;
        if (out < -2147483648LL) out = -2147483648LL;

        z->z1 = (int64_t)s->b1 * y - (int64_t)s->a1 * out + z->z2;
        z->z2 = (int64_t)s->b2 * y - (int64_t)s->a2 * out;
        y = (int32_t)out;
    }
    return y;
}

#endif
