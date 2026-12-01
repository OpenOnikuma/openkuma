/* OpenKuma glue: the only file that talks to the vendor SDK.
 *
 * Rules this file follows:
 *   1. It runs the supervisor on a 10 ms user timer, after board_init().
 *   2. With no modules registered it does nothing but count — so linking it
 *      into an otherwise stock firmware cannot change behaviour.
 *   3. It never touches the audio path directly. Audio modules attach later,
 *      through the same register/probe/init path the supervisor already tests.
 *   4. Every entry point is safe to call with a null/zero argument.
 */
#include "ok_core.h"
#include "ok_rcsp.h"
#include "system/timer.h"
#include "app_config.h"

/* Firmware-side state. Static, no allocation. */
static struct ok_core g_core;
static struct ok_boot_info g_boot;
static struct ok_rcsp g_rcsp;

/* Also serves as a build stamp: if this string is in the image, the layer is. */
const char ok_fw_version[] = "OpenKuma 0.7.0";
static u16 g_timer;
static u32 g_ticks;

static ok_ms_t fw_now(void *ctx);
static void log_to_uart(void *ctx, const char *fmt, ...);

/* Provided by ok_app_rcsp.c */
void ok_app_rcsp_register(struct ok_rcsp *r);
/* Provided by ok_app_modules.c */
void ok_app_modules_register(struct ok_core *c, struct ok_boot_info *b);

static void fw_tick(void *priv)
{
    (void)priv;
    g_ticks++;
    ok_core_tick(&g_core);
}

void ok_app_init(void)
{
    ok_core_init(&g_core, &g_boot, fw_now, 0, log_to_uart, 0);
    ok_rcsp_init(&g_rcsp, &g_core);
    ok_app_rcsp_register(&g_rcsp);
    ok_app_modules_register(&g_core, &g_boot);

    /* Core bring-up succeeded if we are running at all: the board already
     * powered the DAC, clocks and BT stack before calling us. */
    ok_core_bringup(&g_core, 0);

    g_timer = usr_timer_add(0, fw_tick, 10, 0);
}

/* Bytes from the transport (BLE/SPP/USB). Returns 0 when handled, negative
 * when rejected. Never faults the caller. */
int ok_app_rcsp_feed(const u8 *data, u32 len)
{
    struct ok_frame resp;
    enum ok_rc ok = ok_rcsp_dispatch(&g_rcsp, data, len, &resp);
    return (int)ok;
}

/* Vendor RCSP hook path: one request frame in, one response frame out.
 * Returns the response length, or 0 when the request was malformed (the
 * caller then answers with a plain NAK rather than nothing). */
int ok_app_rcsp_exchange(const unsigned char *in, unsigned int inlen,
                         unsigned char *out, unsigned int cap)
{
    struct ok_frame req, resp;
    int n;

    if (!in || !out) return 0;
    if (ok_frame_decode(in, inlen, &req) != OK_OK) return 0;

    memset(&resp, 0, sizeof(resp));
    enum ok_rc rc = ok_rcsp_dispatch(&g_rcsp, in, inlen, &resp);
    if (rc == OK_E_NOTSUP) {
        /* Answer explicitly: the app must distinguish "unknown" from "lost". */
        resp.type = req.type;
        resp.seq = req.seq;
        resp.len = 1;
        resp.payload[0] = 0x7F;
    } else if (rc != OK_OK) {
        resp.type = req.type;
        resp.seq = req.seq;
        resp.len = 1;
        resp.payload[0] = (unsigned char)(0x80 | (unsigned char)(-rc));
    }
    n = ok_frame_encode(&resp, out, cap);
    return n > 0 ? n : 0;
}

const char *ok_app_version(void) { return ok_fw_version; }

u32 ok_app_uptime_ms(void) { return g_ticks * 10u; }
int ok_app_safe_mode(void) { return g_boot.safe_mode; }
u32 ok_app_boot_count(void) { return g_boot.boot_count; }

/* Vendor log function is available, but a headset has no console by default;
 * keep this quiet unless a debug build asks for it. */
static void log_to_uart(void *ctx, const char *fmt, ...)
{
    (void)ctx; (void)fmt;
}

static ok_ms_t fw_now(void *ctx)
{
    (void)ctx;
    return (ok_ms_t)(g_ticks * 10u);
}
