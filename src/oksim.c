#define _GNU_SOURCE
/* oksim - host emulator for the OpenKuma kernel/shell split.
 *
 * Runs the same supervisor and PEQ/RCSP code that goes into the firmware, on
 * a virtual millisecond clock, so boot-order and fault-containment behaviour
 * is testable without hardware. This is how we prove a bad module cannot
 * brick the headset: the tests below are the proof, not a claim.
 *
 *   make -C src test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "ok_core.h"
#include "ok_peq.h"
#include "ok_rcsp.h"

/* ---------- tiny test harness ---------- */

static int g_fail, g_pass;
static const char *g_case;

static void check(int cond, const char *what)
{
    if (cond) { g_pass++; return; }
    g_fail++;
    printf("  FAIL [%s] %s\n", g_case, what);
}

static void check_near(double got, double want, double tol, const char *what)
{
    if (fabs(got - want) <= tol) { g_pass++; return; }
    g_fail++;
    printf("  FAIL [%s] %s: got %.4f want %.4f (tol %.4f)\n", g_case, what, got, want, tol);
}

/* ---------- virtual clock ---------- */

static ok_ms_t g_now;
static ok_ms_t vnow(void *ctx) { (void)ctx; return g_now; }

/* ---------- fake modules ---------- */

struct fake {
    const char *name;
    enum ok_rc probe_rc;
    enum ok_rc init_rc;
    ok_ms_t init_cost;
    ok_ms_t tick_cost;
    int ticks;
};

static enum ok_rc f_probe(struct ok_module *m)
{
    struct fake *f = m->priv;
    return f->probe_rc;
}

static enum ok_rc f_init(struct ok_module *m)
{
    struct fake *f = m->priv;
    g_now += f->init_cost;          /* a slow/hanging init burns real time */
    return f->init_rc;
}

static void f_tick(struct ok_module *m)
{
    struct fake *f = m->priv;
    f->ticks++;
    g_now += f->tick_cost;
}

static const struct ok_module_ops f_ops = { f_probe, f_init, f_tick, 0 };

/* ---------- PEQ tests ---------- */

static void test_peq(void)
{
    struct ok_peq p;
    int i;

    g_case = "peq flat";
    ok_peq_init(&p, 48000.0);
    ok_peq_preset_flat(&p);
    for (i = 0; i < 40; i++) {
        double f = 20.0 * pow(1000.0, i / 39.0);   /* 20 Hz .. 20 kHz */
        check_near(ok_peq_response_db(&p, f), 0.0, 0.01, "flat response");
    }

    g_case = "peq +6dB@1k";
    ok_peq_init(&p, 48000.0);
    ok_peq_set_band(&p, 5, 1000.0, 6.0, 1.4);
    check(ok_peq_commit(&p) == OK_OK, "commit stable");
    check_near(ok_peq_response_db(&p, 1000.0), 6.0, 0.15, "peak at centre");
    check_near(ok_peq_response_db(&p, 100.0), 0.0, 0.35, "no effect an octave away");

    g_case = "peq invalid";
    ok_peq_init(&p, 48000.0);
    check(ok_peq_set_band(&p, 0, 30000.0, 0.0, 1.0) == OK_E_INVAL, "reject above nyquist");
    check(ok_peq_set_band(&p, 0, 100.0, 0.0, 0.0) == OK_E_INVAL, "reject q=0");
    check(ok_peq_set_band(&p, 0, 100.0, 40.0, 1.0) == OK_E_INVAL, "reject +40 dB");
    check(ok_peq_set_band(&p, 99, 100.0, 0.0, 1.0) == OK_E_INVAL, "reject bad index");

    g_case = "peq signal";
    ok_peq_init(&p, 48000.0);
    ok_peq_set_band(&p, 5, 1000.0, 6.0, 1.4);
    ok_peq_commit(&p);
    {
        double peak_in = 0.0, peak_out = 0.0;
        int n;
        for (n = 0; n < 48000; n++) {
            double x = sin(2.0 * M_PI * 1000.0 * n / 48000.0);
            double y = ok_peq_process(&p, x);
            if (n > 24000) {                 /* after the transient */
                if (fabs(x) > peak_in) peak_in = fabs(x);
                if (fabs(y) > peak_out) peak_out = fabs(y);
            }
            check(isfinite(y), "output finite");
            if (!isfinite(y)) break;
        }
        /* +6 dB is 1.995x; allow the filter's own skirt. */
        check_near(peak_out / peak_in, 1.995, 0.10, "process gain matches response");
    }
}

/* ---------- RCSP tests ---------- */

static enum ok_rc h_ping(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx;
    if (req->len != 0) return OK_E_INVAL;
    if (resp) { resp->type = req->type; resp->seq = req->seq; resp->len = 1; resp->payload[0] = 0xA5; }
    return OK_OK;
}

static void test_rcsp(void)
{
    struct ok_rcsp r;
    struct ok_frame f, out;
    uint8_t buf[OK_RCSP_MAX_PAYLOAD + OK_RCSP_HDR];

    g_case = "rcsp roundtrip";
    memset(&f, 0, sizeof(f));
    f.type = OK_CMD_PING;
    f.seq = 7;
    f.len = 3;
    memcpy(f.payload, "abc", 3);
    int n = ok_frame_encode(&f, buf, sizeof(buf));
    check(n == OK_RCSP_HDR + 3, "encoded length");
    memset(&out, 0, sizeof(out));
    check(ok_frame_decode(buf, (size_t)n, &out) == OK_OK, "decode ok");
    check(out.type == f.type && out.seq == f.seq && out.len == f.len, "fields survive");
    check(memcmp(out.payload, f.payload, 3) == 0, "payload survives");

    g_case = "rcsp corrupt";
    buf[6] ^= 0xFF;
    check(ok_frame_decode(buf, (size_t)n, &out) == OK_E_INVAL, "crc rejects corruption");
    buf[0] = 0;
    check(ok_frame_decode(buf, (size_t)n, &out) == OK_E_INVAL, "magic rejects");
    check(ok_frame_decode(buf, 3, &out) == OK_E_INVAL, "short frame rejects");

    g_case = "rcsp dispatch";
    ok_rcsp_init(&r, 0);
    ok_rcsp_bind(&r, OK_CMD_PING, h_ping);
    memset(&f, 0, sizeof(f));
    f.type = OK_CMD_PING;
    f.seq = 9;
    n = ok_frame_encode(&f, buf, sizeof(buf));
    check(ok_rcsp_dispatch(&r, buf, (size_t)n, &out) == OK_OK, "known command runs");
    check(out.payload[0] == 0xA5, "handler response");
    memset(&f, 0, sizeof(f));
    f.type = 0x7E;                       /* unknown */
    n = ok_frame_encode(&f, buf, sizeof(buf));
    check(ok_rcsp_dispatch(&r, buf, (size_t)n, &out) == OK_E_NOTSUP, "unknown is NOTSUP, not fatal");
    memset(&f, 0, sizeof(f));
    f.type = OK_CMD_PING;
    f.len = OK_RCSP_MAX_PAYLOAD;
    n = ok_frame_encode(&f, buf, sizeof(buf));
    check(n > 0, "max payload encodes");
    buf[6] ^= 1;
    check(ok_rcsp_dispatch(&r, buf, (size_t)n, &out) == OK_E_INVAL, "bad crc never reaches handler");
}

/* ---------- supervisor tests ---------- */

static void test_supervisor(void)
{
    struct ok_core c;
    struct ok_boot_info boot;
    struct ok_module anc, voice, peq;
    struct fake f_anc = { "anc", OK_E_UNAVAILABLE, OK_OK, 0, 0, 0 };
    struct fake f_voice = { "voice", OK_OK, OK_OK, 500, 0, 0 };
    struct fake f_peq = { "peq", OK_OK, OK_OK, 5, 0, 0 };
    int i;

    g_case = "supervisor containment";
    memset(&boot, 0, sizeof(boot));
    memset(&c, 0, sizeof(c));

    anc.name = "anc";   anc.ops = &f_ops; anc.priv = &f_anc;   anc.budget_ms = 100;
    voice.name = "voice"; voice.ops = &f_ops; voice.priv = &f_voice; voice.budget_ms = 100;
    peq.name = "peq";   peq.ops = &f_ops; peq.priv = &f_peq;   peq.budget_ms = 100;

    g_now = 1000;
    ok_core_init(&c, &boot, vnow, 0, 0, 0);
    ok_core_register(&c, &anc);
    ok_core_register(&c, &voice);
    ok_core_register(&c, &peq);
    check(ok_core_bringup(&c, 0) == OK_OK, "core brings up");

    for (i = 0; i < 6; i++) ok_core_tick(&c);

    check(anc.state == OK_ST_UNAVAILABLE, "missing prerequisites -> unavailable");
    check(voice.state == OK_ST_FAULTED, "slow init -> faulted");
    check(peq.state == OK_ST_RUNNING, "healthy module keeps running");
    check(boot.healthy == 1, "core stayed healthy");
    check(boot.boot_count == 0, "no false boot failure recorded");

    g_case = "supervisor tick overrun";
    f_peq.tick_cost = 200;      /* over a 100 ms budget, twice */
    ok_core_tick(&c);
    check(peq.state == OK_ST_RUNNING, "first overrun is tolerated");
    ok_core_tick(&c);
    check(peq.state == OK_ST_FAULTED, "second overrun disables the module");
    check(boot.boot_count == 0, "shell fault never counts as boot failure");

    g_case = "supervisor safe mode";
    memset(&boot, 0, sizeof(boot));
    memset(&c, 0, sizeof(c));
    boot.boot_count = OK_BOOT_SAFE_AFTER;
    f_peq.tick_cost = 0;
    peq.state = OK_ST_PROBED; voice.state = OK_ST_PROBED; anc.state = OK_ST_PROBED;
    g_now = 0;
    ok_core_init(&c, &boot, vnow, 0, 0, 0);
    ok_core_register(&c, &anc);
    ok_core_register(&c, &voice);
    ok_core_register(&c, &peq);
    ok_core_bringup(&c, 0);
    for (i = 0; i < 6; i++) ok_core_tick(&c);
    check(boot.safe_mode == 1, "repeated failed boots enter safe mode");
    check(boot.usb_forced == 1, "safe mode keeps USB reachable");
    check(anc.state == OK_ST_UNAVAILABLE && peq.state == OK_ST_UNAVAILABLE,
          "all non-critical modules skipped");

    g_case = "counter clears";
    boot.boot_count = 3;
    boot.healthy = 1;
    g_now = 0;
    ok_core_init(&c, &boot, vnow, 0, 0, 0);
    ok_core_bringup(&c, 0);
    for (i = 0; i < (int)(OK_HEALTHY_HOLD_MS / 10) + 3; i++) { g_now += 10; ok_core_tick(&c); }
    check(boot.boot_count == 0, "a stable boot clears the counter");
}

int main(void)
{
    printf("oksim: OpenKuma kernel/shell emulator\n");
    test_peq();
    test_rcsp();
    test_supervisor();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
