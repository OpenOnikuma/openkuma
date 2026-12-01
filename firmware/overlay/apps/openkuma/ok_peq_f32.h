/* float32 DF2T path: the accuracy/speed sweet spot on pi32v2.
 *
 * pi32v2 has a single-precision FPU, so float is native and double is
 * soft-float. DF2T with float state avoids the fixed-point rounding bias that
 * costs ~1/(1-pole radius) per stage, while staying in hardware arithmetic.
 */
#ifndef OK_PEQ_F32_H
#define OK_PEQ_F32_H

#include "ok_types.h"

#define OK_F32_BANDS 10

struct ok_sec32 {
    float b0, b1, b2, a1, a2;
};

struct ok_st32 {
    float z1, z2;
};

struct ok_peq_f32 {
    struct ok_sec32 sec[OK_F32_BANDS];
    struct ok_st32 st[OK_F32_BANDS];
    int nbands;
};

struct ok_biquad;

enum ok_rc ok_peq_f32_from_double(struct ok_peq_f32 *p, const struct ok_biquad *sec, int n);
void ok_peq_f32_reset(struct ok_peq_f32 *p);

static inline float ok_peq_f32_process(struct ok_peq_f32 *p, float x)
{
    int i;
    float y = x;
    for (i = 0; i < p->nbands; i++) {
        const struct ok_sec32 *s = &p->sec[i];
        struct ok_st32 *z = &p->st[i];
        float out = s->b0 * y + z->z1;
        z->z1 = s->b1 * y - s->a1 * out + z->z2;
        z->z2 = s->b2 * y - s->a2 * out;
        y = out;
    }
    return y;
}

#endif
