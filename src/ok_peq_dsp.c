#include "ok_peq_dsp.h"
#include "ok_peq.h"
#include <string.h>

static int q30(double v, int64_t *out)
{
    double s = v * (double)OK_DSP_ONE;
    if (!(s > -9.2e18 && s < 9.2e18)) return -1;
    *out = (int64_t)(s >= 0 ? s + 0.5 : s - 0.5);
    return 0;
}

enum ok_rc ok_peq_dsp_from_double(struct ok_peq_dsp *d, const struct ok_biquad *sec, int n)
{
    int i;
    if (n < 0 || n > 10) return OK_E_INVAL;
    memset(d, 0, sizeof(*d));
    d->nbands = n;
    for (i = 0; i < n; i++) {
        if (q30(sec[i].b0, &d->sec[i].b0) || q30(sec[i].b1, &d->sec[i].b1) ||
            q30(sec[i].b2, &d->sec[i].b2) || q30(sec[i].a1, &d->sec[i].a1) ||
            q30(sec[i].a2, &d->sec[i].a2))
            return OK_E_INVAL;
    }
    return OK_OK;
}

void ok_peq_dsp_reset(struct ok_peq_dsp *d)
{
    memset(d->st, 0, sizeof(d->st));
}
