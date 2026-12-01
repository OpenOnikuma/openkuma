/* OpenKuma shell transport frame.
 *
 * Everything the app can ask the headset to do goes through this envelope.
 * Properties that matter for the kernel/shell split:
 *   - a frame is validated before any handler runs (magic, length, CRC);
 *   - an unknown or unsupported command answers OK_E_NOTSUP, it does not
 *     fault the transport or the caller;
 *   - a handler can only return a negative code; it has no path to the core.
 */
#ifndef OK_RCSP_H
#define OK_RCSP_H

#include "ok_types.h"

#define OK_RCSP_MAGIC 0x4F4B        /* "OK" */
#define OK_RCSP_MAX_PAYLOAD 256
#define OK_RCSP_HDR 8               /* magic(2) type(1) seq(1) len(2) crc(2) */

enum ok_cmd {
    OK_CMD_PING = 0x01,
    OK_CMD_DEV_INFO = 0x02,
    OK_CMD_EQ_SET_BAND = 0x10,
    OK_CMD_EQ_PRESET = 0x11,
    OK_CMD_EQ_GET_CURVE = 0x12,
    OK_CMD_PREAMP = 0x13,
    OK_CMD_LIMITER = 0x14,
    OK_CMD_CROSSFEED = 0x15,
    OK_CMD_LOUDNESS = 0x16,
    OK_CMD_BALANCE = 0x17,
    OK_CMD_MONO = 0x18,
    OK_CMD_DRC = 0x19,
    OK_CMD_CODECS = 0x1A,
    OK_CMD_ANC_MODE = 0x20,
    OK_CMD_VOICE_PACK = 0x30,
    OK_CMD_GESTURE_MAP = 0x40,
    OK_CMD_OTA_BEGIN = 0x50,
    OK_CMD_OTA_CHUNK = 0x51,
    OK_CMD_OTA_COMMIT = 0x52,
};

struct ok_frame {
    uint8_t type;
    uint8_t seq;
    uint16_t len;
    uint8_t payload[OK_RCSP_MAX_PAYLOAD];
};

/* Returns the framed length written to out, or a negative ok_rc. */
int ok_frame_encode(const struct ok_frame *f, uint8_t *out, size_t out_cap);
/* Returns OK_OK and fills f, or OK_E_INVAL for a corrupt/short/oversized frame. */
enum ok_rc ok_frame_decode(const uint8_t *in, size_t in_len, struct ok_frame *f);

typedef enum ok_rc (*ok_handler_fn)(struct ok_frame *req, struct ok_frame *resp, void *ctx);

#define OK_MAX_HANDLERS 16

struct ok_rcsp {
    struct { uint8_t type; ok_handler_fn fn; } h[OK_MAX_HANDLERS];
    int n;
    void *ctx;
};

void ok_rcsp_init(struct ok_rcsp *r, void *ctx);
enum ok_rc ok_rcsp_bind(struct ok_rcsp *r, uint8_t type, ok_handler_fn fn);
/* Runs one inbound frame. Never returns a fatal error: a missing handler is
 * OK_E_NOTSUP, a rejected frame is OK_E_INVAL. */
enum ok_rc ok_rcsp_dispatch(struct ok_rcsp *r, const uint8_t *in, size_t in_len,
                            struct ok_frame *resp);

#endif
