#include "ok_rcsp.h"
#include <string.h>

static uint16_t crc16_ccitt(const uint8_t *d, size_t n)
{
    uint16_t crc = 0;
    size_t i;
    int j;
    for (i = 0; i < n; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (j = 0; j < 8; j++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

int ok_frame_encode(const struct ok_frame *f, uint8_t *out, size_t out_cap)
{
    /* Layout: magic(2) type(1) seq(1) len(2) payload(len) crc(2).
     * The CRC trails the payload so the covered range is contiguous. */
    size_t need = OK_RCSP_HDR + f->len;
    if (f->len > OK_RCSP_MAX_PAYLOAD) return OK_E_NOSPC;
    if (out_cap < need) return OK_E_NOSPC;

    out[0] = (uint8_t)(OK_RCSP_MAGIC >> 8);
    out[1] = (uint8_t)(OK_RCSP_MAGIC & 0xff);
    out[2] = f->type;
    out[3] = f->seq;
    out[4] = (uint8_t)(f->len >> 8);
    out[5] = (uint8_t)(f->len & 0xff);
    if (f->len) memcpy(out + 6, f->payload, f->len);
    uint16_t c = crc16_ccitt(out, 6 + f->len);
    out[6 + f->len] = (uint8_t)(c >> 8);
    out[7 + f->len] = (uint8_t)(c & 0xff);
    return (int)need;
}

enum ok_rc ok_frame_decode(const uint8_t *in, size_t in_len, struct ok_frame *f)
{
    if (!in || in_len < OK_RCSP_HDR) return OK_E_INVAL;
    uint16_t magic = (uint16_t)((in[0] << 8) | in[1]);
    if (magic != OK_RCSP_MAGIC) return OK_E_INVAL;

    f->type = in[2];
    f->seq = in[3];
    f->len = (uint16_t)((in[4] << 8) | in[5]);
    if (f->len > OK_RCSP_MAX_PAYLOAD) return OK_E_NOSPC;
    if (in_len < (size_t)(OK_RCSP_HDR + f->len)) return OK_E_INVAL;

    uint16_t want = (uint16_t)((in[6 + f->len] << 8) | in[7 + f->len]);
    uint16_t got = crc16_ccitt(in, 6 + f->len);
    if (want != got) return OK_E_INVAL;

    if (f->len) memcpy(f->payload, in + 6, f->len);
    return OK_OK;
}

void ok_rcsp_init(struct ok_rcsp *r, void *ctx)
{
    memset(r, 0, sizeof(*r));
    r->ctx = ctx;
}

enum ok_rc ok_rcsp_bind(struct ok_rcsp *r, uint8_t type, ok_handler_fn fn)
{
    int i;
    for (i = 0; i < r->n; i++)
        if (r->h[i].type == type) { r->h[i].fn = fn; return OK_OK; }
    if (r->n >= OK_MAX_HANDLERS) return OK_E_NOSPC;
    r->h[r->n].type = type;
    r->h[r->n].fn = fn;
    r->n++;
    return OK_OK;
}

enum ok_rc ok_rcsp_dispatch(struct ok_rcsp *r, const uint8_t *in, size_t in_len,
                            struct ok_frame *resp)
{
    struct ok_frame req;
    enum ok_rc rc = ok_frame_decode(in, in_len, &req);
    int i;

    if (resp) { memset(resp, 0, sizeof(*resp)); resp->seq = req.seq; }
    if (rc != OK_OK) return rc;

    for (i = 0; i < r->n; i++) {
        if (r->h[i].type != req.type) continue;
        if (resp) { resp->type = req.type; resp->len = 0; }
        return r->h[i].fn(&req, resp, r->ctx);
    }
    /* No handler: this is a shell-level answer, never a core fault. */
    if (resp) { resp->type = req.type; resp->len = 0; }
    return OK_E_NOTSUP;
}
