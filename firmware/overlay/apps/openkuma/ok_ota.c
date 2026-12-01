#include "ok_ota.h"
#include <string.h>

static uint16_t crc16_ccitt(const uint8_t *d, uint32_t n)
{
    uint16_t crc = 0;
    uint32_t i;
    int j;
    for (i = 0; i < n; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (j = 0; j < 8; j++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

void ok_ota_init(struct ok_ota *o, ok_ota_write_fn write, ok_ota_verify_fn verify, void *ctx)
{
    memset(o, 0, sizeof(*o));
    o->state = OK_OTA_IDLE;
    o->write = write;
    o->verify = verify;
    o->ctx = ctx;
}

enum ok_rc ok_ota_begin(struct ok_ota *o, uint32_t base, uint32_t total,
                        const uint8_t hash16[16], uint32_t max_size)
{
    if (!o || !hash16) return OK_E_INVAL;
    if (o->state == OK_OTA_RECEVING) return OK_E_BUSY;
    if (total == 0 || total > max_size) return OK_E_NOSPC;
    /* The one refusal that matters: never write the boot layer. */
    if (base < OK_OTA_BOOT_LAYER_END) return OK_E_INVAL;
    if (base + total < base) return OK_E_INVAL;          /* overflow */

    o->base = base;
    o->total = total;
    o->written = 0;
    o->chunks = 0;
    memcpy(o->expected, hash16, 16);
    o->state = OK_OTA_RECEVING;
    return OK_OK;
}

enum ok_rc ok_ota_chunk(struct ok_ota *o, uint32_t offset, const uint8_t *data,
                        uint32_t len, uint16_t crc)
{
    if (!o || !data) return OK_E_INVAL;
    if (o->state != OK_OTA_RECEVING) return OK_E_INVAL;
    if (offset != o->written) return OK_E_INVAL;          /* must be sequential */
    if (len == 0 || o->written + len > o->total) return OK_E_NOSPC;
    if (crc16_ccitt(data, len) != crc) return OK_E_INVAL;

    if (!o->write || o->write(o->ctx, o->base + offset, data, len) != 0) {
        o->state = OK_OTA_FAILED;
        return OK_E_FAULT;
    }
    o->written += len;
    o->chunks++;
    if (o->written == o->total) o->state = OK_OTA_READY;
    return OK_OK;
}

enum ok_rc ok_ota_commit(struct ok_ota *o)
{
    if (!o) return OK_E_INVAL;
    if (o->state != OK_OTA_READY) return OK_E_INVAL;
    if (o->verify && o->verify(o->ctx, o->expected) != 0) {
        o->state = OK_OTA_FAILED;
        return OK_E_INVAL;
    }
    o->state = OK_OTA_COMMITTED;
    return OK_OK;
}

void ok_ota_abort(struct ok_ota *o)
{
    if (!o) return;
    o->written = 0;
    o->chunks = 0;
    o->state = OK_OTA_IDLE;
}
