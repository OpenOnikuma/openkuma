#include "ok_peq_f32.h"
#include "ok_peq.h"
#include <string.h>

enum ok_rc ok_peq_f32_from_double(struct ok_peq_f32 *p, const struct ok_biquad *sec, int n)
{
    int i;
    if (n < 0 || n > OK_F32_BANDS) return OK_E_INVAL;
    memset(p, 0, sizeof(*p));
    p->nbands = n;
    for (i = 0; i < n; i++) {
        p->sec[i].b0 = (float)sec[i].b0;
        p->sec[i].b1 = (float)sec[i].b1;
        p->sec[i].b2 = (float)sec[i].b2;
        p->sec[i].a1 = (float)sec[i].a1;
        p->sec[i].a2 = (float)sec[i].a2;
    }
    return OK_OK;
}

void ok_peq_f32_reset(struct ok_peq_f32 *p)
{
    memset(p->st, 0, sizeof(p->st));
}
