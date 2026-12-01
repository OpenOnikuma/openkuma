#include "ok_peq_fx.h"
#include "ok_peq.h"
#include <string.h>

static int quantize(double v, int32_t *out)
{
    double s = v * (double)OK_PEQ_FX_ONE;
    if (!(s > -2147483648.0 && s < 2147483647.0)) return -1;
    *out = (int32_t)(s >= 0 ? s + 0.5 : s - 0.5);
    return 0;
}

enum ok_rc ok_peq_fx_from_double(struct ok_peq_fx *fx, const struct ok_biquad *sec, int n)
{
    int i;
    if (n < 0 || n > 10) return OK_E_INVAL;
    memset(fx, 0, sizeof(*fx));
    fx->nbands = n;
    for (i = 0; i < n; i++) {
        if (quantize(sec[i].b0, &fx->sec[i].b0) ||
            quantize(sec[i].b1, &fx->sec[i].b1) ||
            quantize(sec[i].b2, &fx->sec[i].b2) ||
            quantize(sec[i].a1, &fx->sec[i].a1) ||
            quantize(sec[i].a2, &fx->sec[i].a2))
            return OK_E_INVAL;
    }
    return OK_OK;
}

void ok_peq_fx_reset(struct ok_peq_fx *fx)
{
    memset(fx->st, 0, sizeof(fx->st));
}
