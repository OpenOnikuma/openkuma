/* OTA policy: what is allowed to be written, checked before any flash erase.
 *
 * The transport (BLE RCSP or USB) only hands us chunks. Everything dangerous
 * is decided here:
 *   - the target range may never intersect the boot layer (0x0..0x1000);
 *   - the image must fit the app area budget;
 *   - every chunk is sequential and CRC-checked;
 *   - the whole image hash is verified before commit;
 *   - a failed session leaves the previous image untouched.
 *
 * Flash writes go through a callback so the same state machine is testable on
 * the host against a memory buffer.
 */
#ifndef OK_OTA_H
#define OK_OTA_H

#include "ok_types.h"
#include <stdint.h>

#define OK_OTA_BOOT_LAYER_END 0x1000u

enum ok_ota_state {
    OK_OTA_IDLE = 0,
    OK_OTA_RECEVING,
    OK_OTA_READY,      /* complete and verified, waiting for commit */
    OK_OTA_COMMITTED,
    OK_OTA_FAILED,
};

/* Write a chunk at an absolute flash offset. Return 0 on success. */
typedef int (*ok_ota_write_fn)(void *ctx, uint32_t offset, const uint8_t *data, uint32_t len);
/* Verify the final image hash. Return 0 when it matches. */
typedef int (*ok_ota_verify_fn)(void *ctx, const uint8_t expected[16]);

struct ok_ota {
    enum ok_ota_state state;
    uint32_t base;          /* first byte of the target region */
    uint32_t total;         /* expected image size */
    uint32_t written;       /* bytes accepted so far */
    uint8_t expected[16];   /* truncated BLAKE3 of the whole image */
    ok_ota_write_fn write;
    ok_ota_verify_fn verify;
    void *ctx;
    uint32_t chunks;
};

void ok_ota_init(struct ok_ota *o, ok_ota_write_fn write, ok_ota_verify_fn verify, void *ctx);

/* Starts a session. Refuses any range that touches the boot layer or exceeds
 * max_size. */
enum ok_rc ok_ota_begin(struct ok_ota *o, uint32_t base, uint32_t total,
                        const uint8_t hash16[16], uint32_t max_size);

/* offset must equal the number of bytes already accepted. crc16 is over the
 * chunk payload. */
enum ok_rc ok_ota_chunk(struct ok_ota *o, uint32_t offset, const uint8_t *data,
                        uint32_t len, uint16_t crc16);

/* Verifies the hash and marks the image ready. Does not reboot. */
enum ok_rc ok_ota_commit(struct ok_ota *o);

void ok_ota_abort(struct ok_ota *o);

#endif
