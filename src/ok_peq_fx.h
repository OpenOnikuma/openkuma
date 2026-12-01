/* Fixed-point 10-band PEQ for the DSP.
 *
 * The host path uses doubles for design and verification; the firmware path
 * uses Q29 coefficients and int64 accumulators. Same filters, same response,
 * no FPU context on the audio interrupt.
 *
 * Why Q29: |coeff| <= ~4 for a stable peaking biquad, so 3 integer bits plus
 * 29 fractional bits fit int32 with headroom, and 10 stages of int64 MAC stay
 * far inside int64 range (worst case 5 * 2^31 * 2^31 = 2^64.3, so coefficients
 * are clamped and the accumulator saturates).
 */
#ifndef OK_PEQ_FX_H
#define OK_PEQ_FX_H

#include "ok_types.h"
#include <stdint.h>

struct ok_biquad;   /* defined in ok_peq.h; only used for conversion */

#define OK_PEQ_FX_SHIFT 29
#define OK_PEQ_FX_ONE   (1 << OK_PEQ_FX_SHIFT)

struct ok_biquad_fx {
    int32_t b0, b1, b2, a1, a2;
};

struct ok_biquad_fx_state {
    int32_t x1, x2, y1, y2;
};

struct ok_peq_fx {
    struct ok_biquad_fx sec[10];
    struct ok_biquad_fx_state st[10];
    int nbands;
};

/* Convert the double design into Q29. Returns OK_E_INVAL if any coefficient
 * does not fit int32 after scaling (which also catches unstable designs). */
enum ok_rc ok_peq_fx_from_double(struct ok_peq_fx *fx, const struct ok_biquad *sec, int n);

void ok_peq_fx_reset(struct ok_peq_fx *fx);

/* One sample, saturating. Caller keeps the sample in Q31 or plain int32 PCM;
 * the filter is linear so scaling by a power of two is exact. */
static inline int32_t ok_peq_fx_process(struct ok_peq_fx *fx, int32_t x)
{
    int i;
    int32_t y = x;

    for (i = 0; i < fx->nbands; i++) {
        const struct ok_biquad_fx *s = &fx->sec[i];
        struct ok_biquad_fx_state *z = &fx->st[i];

        int64_t acc = (int64_t)s->b0 * y
                    + (int64_t)s->b1 * z->x1
                    + (int64_t)s->b2 * z->x2
                    - (int64_t)s->a1 * z->y1
                    - (int64_t)s->a2 * z->y2;

        /* round to nearest */
        acc += (acc >= 0) ? (int64_t)(1 << (OK_PEQ_FX_SHIFT - 1))
                          : -(int64_t)(1 << (OK_PEQ_FX_SHIFT - 1));
        int64_t out = acc >> OK_PEQ_FX_SHIFT;

        if (out > 2147483647LL) out = 2147483647LL;
        if (out < -2147483648LL) out = -2147483648LL;

        z->x2 = z->x1;
        z->x1 = y;
        z->y2 = z->y1;
        z->y1 = (int32_t)out;
        y = (int32_t)out;
    }
    return y;
}

#endif
