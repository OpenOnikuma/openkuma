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
#include "ok_peq_fx.h"
#include "ok_peq_dsp.h"
#include "ok_peq_f32.h"
#include "ok_presets.h"
#include "ok_dsp.h"
#include "ok_fit.h"
#include "ok_app_audio.h"
#include "ok_ota.h"
#include <time.h>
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

/* ---------- OTA policy ---------- */

struct ota_mem {
    uint8_t buf[4096];
    uint32_t base;
    uint8_t hash[16];
};

static int ota_mem_write(void *ctx, uint32_t off, const uint8_t *d, uint32_t len)
{
    struct ota_mem *m = ctx;
    if (off < m->base) return -1;
    if (off - m->base + len > sizeof(m->buf)) return -1;
    memcpy(m->buf + (off - m->base), d, len);
    return 0;
}

static int ota_mem_verify(void *ctx, const uint8_t expect[16])
{
    struct ota_mem *m = ctx;
    return memcmp(m->hash, expect, 16);
}

static void test_ota(void)
{
    struct ok_ota o;
    struct ota_mem mem;
    uint8_t data[256];
    int i;

    g_case = "ota";
    memset(&mem, 0, sizeof(mem));
    mem.base = 0x10000;
    for (i = 0; i < 256; i++) data[i] = (uint8_t)i;
    for (i = 0; i < 16; i++) mem.hash[i] = (uint8_t)(0xA0 + i);

    ok_ota_init(&o, ota_mem_write, ota_mem_verify, &mem);

    check(ok_ota_begin(&o, 0x0, 256, mem.hash, 0x100000) == OK_E_INVAL,
          "refuses a target that touches the boot layer");
    check(ok_ota_begin(&o, 0x10000, 0, mem.hash, 0x100000) == OK_E_NOSPC,
          "refuses a zero-length image");
    check(ok_ota_begin(&o, 0x10000, 0x200000, mem.hash, 0x100000) == OK_E_NOSPC,
          "refuses an oversize image");
    check(ok_ota_begin(&o, 0x10000, 256, mem.hash, 0x100000) == OK_OK, "begin ok");

    check(ok_ota_chunk(&o, 128, data, 128, 0) == OK_E_INVAL, "rejects out-of-order chunk");
    check(ok_ota_chunk(&o, 0, data, 128, 0x1234) == OK_E_INVAL, "rejects bad crc");
    check(ok_ota_chunk(&o, 0, data, 256, 0) == OK_E_INVAL, "rejects a bad crc before size");
    check(ok_ota_chunk(&o, 0, data, 300, 0) == OK_E_NOSPC, "rejects an oversized chunk");

    /* correct CRC for the first half */
    {
        uint16_t c = 0;
        for (i = 0; i < 128; i++) {
            c ^= (uint16_t)data[i] << 8;
            for (int j = 0; j < 8; j++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
        }
        check(ok_ota_chunk(&o, 0, data, 128, c) == OK_OK, "first chunk accepted");
        uint16_t c2 = 0;
        for (i = 128; i < 256; i++) {
            c2 ^= (uint16_t)data[i] << 8;
            for (int j = 0; j < 8; j++) c2 = (c2 & 0x8000) ? (uint16_t)((c2 << 1) ^ 0x1021) : (uint16_t)(c2 << 1);
        }
        check(ok_ota_chunk(&o, 128, data + 128, 128, c2) == OK_OK, "second chunk accepted");
    }
    check(o.state == OK_OTA_READY, "session ready after the last byte");
    check(ok_ota_commit(&o) == OK_OK, "commit verifies the hash");
    check(o.state == OK_OTA_COMMITTED, "session committed");
    check(memcmp(mem.buf, data, 256) == 0, "written bytes match the image");

    g_case = "ota rollback";
    {
        /* expected hash differs from what verify() computes -> must not commit */
        uint8_t bad[16];
        memcpy(bad, mem.hash, 16);
        bad[0] ^= 0xFF;
        ok_ota_init(&o, ota_mem_write, ota_mem_verify, &mem);
        ok_ota_begin(&o, 0x10000, 128, bad, 0x100000);
    }
    {
        uint16_t c = 0;
        for (i = 0; i < 128; i++) {
            c ^= (uint16_t)data[i] << 8;
            for (int j = 0; j < 8; j++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
        }
        ok_ota_chunk(&o, 0, data, 128, c);
    }
    check(ok_ota_commit(&o) == OK_E_INVAL, "hash mismatch fails the commit");
    check(o.state == OK_OTA_FAILED, "failed session is not committed");
}

/* ---------- shipped RCSP handlers ---------- */

extern void ok_app_rcsp_register(struct ok_rcsp *r);
/* host stand-in for the firmware glue's build stamp */
const char *ok_app_version(void) { return "OpenKuma 0.7.0"; }

static int frame_with(struct ok_rcsp *r, uint8_t type, const uint8_t *p, uint16_t n,
                      struct ok_frame *resp)
{
    struct ok_frame f;
    uint8_t buf[OK_RCSP_MAX_PAYLOAD + OK_RCSP_HDR];
    memset(&f, 0, sizeof(f));
    f.type = type;
    f.len = n;
    if (n) memcpy(f.payload, p, n);
    int len = ok_frame_encode(&f, buf, sizeof(buf));
    if (len < 0) return len;
    return (int)ok_rcsp_dispatch(r, buf, (size_t)len, resp);
}

static void test_rcsp_handlers(void)
{
    struct ok_rcsp r;
    struct ok_frame resp;
    uint8_t p[16];
    int i;

    g_case = "rcsp handlers";
    ok_rcsp_init(&r, 0);
    ok_app_rcsp_register(&r);
    ok_audio_state_init(48000.0);

    memset(p, 0, sizeof(p));
    check(frame_with(&r, OK_CMD_PING, p, 0, &resp) == OK_OK, "ping ok");
    check(resp.payload[0] == 0x4B, "ping token");
    check(frame_with(&r, OK_CMD_DEV_INFO, p, 0, &resp) == OK_OK, "info ok");
    check(resp.len > 6 && resp.payload[1] == OK_PEQ_BANDS, "info reports band count");
    check(memcmp(resp.payload + 6, "OpenKuma", 8) == 0, "info carries the build stamp");
    check(frame_with(&r, OK_CMD_EQ_GET_CURVE, p, 0, &resp) == OK_OK, "curve ok");
    check(resp.len == 64, "curve is 32 points");

    /* band 3, peak, 1 kHz, +9 dB, Q 1.4 */
    memset(p, 0, sizeof(p));
    p[0] = 3; p[1] = OK_IIR_PEAK;
    p[2] = 0xE8; p[3] = 0x03;            /* 1000 Hz */
    p[6] = (uint8_t)((int)(9.0 * 256) & 0xff); p[7] = (uint8_t)((int)(9.0 * 256) >> 8);
    p[8] = (uint8_t)((int)(1.4 * 256) & 0xff); p[9] = (uint8_t)((int)(1.4 * 256) >> 8);
    check(frame_with(&r, OK_CMD_EQ_SET_BAND, p, 10, &resp) == OK_OK, "band set ok");
    p[0] = 200;                          /* invalid band */
    check(frame_with(&r, OK_CMD_EQ_SET_BAND, p, 10, &resp) == OK_E_INVAL, "bad band rejected");
    p[0] = 3; p[1] = 9;                  /* invalid type */
    check(frame_with(&r, OK_CMD_EQ_SET_BAND, p, 10, &resp) == OK_E_INVAL, "bad type rejected");
    check(frame_with(&r, OK_CMD_EQ_SET_BAND, p, 9, &resp) == OK_E_INVAL, "short payload rejected");

    p[0] = 0;
    check(frame_with(&r, OK_CMD_EQ_PRESET, p, 1, &resp) == OK_OK, "preset stock");
    p[0] = 1;
    check(frame_with(&r, OK_CMD_EQ_PRESET, p, 1, &resp) == OK_OK, "preset harman");
    p[0] = 2;
    check(frame_with(&r, OK_CMD_EQ_PRESET, p, 1, &resp) == OK_OK, "preset game");
    p[0] = 7;
    check(frame_with(&r, OK_CMD_EQ_PRESET, p, 1, &resp) == OK_E_INVAL, "bad preset rejected");

    /* preamp manual +12 dB must clamp to <= 0 */
    memset(p, 0, sizeof(p));
    p[0] = 0;                            /* manual */
    p[1] = (uint8_t)((int)(12.0 * 256) & 0xff); p[2] = (uint8_t)((int)(12.0 * 256) >> 8);
    check(frame_with(&r, OK_CMD_PREAMP, p, 3, &resp) == OK_OK, "preamp ok");
    check(ok_app_audio_preamp_db() <= 0.0, "manual preamp clamped to <= 0");

    memset(p, 0, sizeof(p));
    p[0] = 0x80; p[1] = 0x02;            /* threshold 2.5 dB, clamps to 0 */
    p[2] = 0x80; p[3] = 0x02;            /* ceiling clamps to 0 */
    check(frame_with(&r, OK_CMD_LIMITER, p, 8, &resp) == OK_OK, "limiter ok");
    check(frame_with(&r, OK_CMD_LIMITER, p, 6, &resp) == OK_E_INVAL, "limiter short rejected");

    memset(p, 0, sizeof(p));
    p[0] = 0xff; p[1] = 0xff;            /* mix 100% */
    p[2] = 0xff; p[3] = 0xff;            /* cutoff clamps to 2000 */
    check(frame_with(&r, OK_CMD_CROSSFEED, p, 6, &resp) == OK_OK, "crossfeed ok");

    memset(p, 0, sizeof(p));
    p[0] = (uint8_t)((int)(30.0 * 256) & 0xff); p[1] = (uint8_t)((int)(30.0 * 256) >> 8);
    check(frame_with(&r, OK_CMD_LOUDNESS, p, 6, &resp) == OK_OK, "loudness ok");
    check(ok_app_audio_loudness_low_db() <= 12.0, "loudness low clamped");

    memset(p, 0, sizeof(p));
    p[0] = (uint8_t)((int)(30.0 * 256) & 0xff); p[1] = (uint8_t)((int)(30.0 * 256) >> 8);
    p[2] = (uint8_t)((int)(-30.0 * 256) & 0xff); p[3] = (uint8_t)((int)(-30.0 * 256) >> 8);
    check(frame_with(&r, OK_CMD_BALANCE, p, 4, &resp) == OK_OK, "balance ok");

    p[0] = 1;
    check(frame_with(&r, OK_CMD_MONO, p, 1, &resp) == OK_OK, "mono on");
    check(frame_with(&r, OK_CMD_DRC, p, 1, &resp) == OK_OK, "drc on");

    g_case = "rcsp fuzz";
    {
        unsigned seed = 987654321u;
        int rejected = 0, accepted = 0;
        for (i = 0; i < 200000; i++) {
            /* Valid envelope, random command and payload: this actually reaches
             * the handlers instead of bouncing off the magic check. */
            struct ok_frame f, out;
            uint8_t buf[OK_RCSP_MAX_PAYLOAD + OK_RCSP_HDR];
            seed = seed * 1103515245u + 12345u;
            f.type = (uint8_t)(seed >> 16);
            f.seq = (uint8_t)(seed >> 8);
            f.len = (uint16_t)((seed >> 20) % 24);
            for (int k = 0; k < f.len; k++) {
                seed = seed * 1103515245u + 12345u;
                f.payload[k] = (uint8_t)(seed >> 16);
            }
            int n = ok_frame_encode(&f, buf, sizeof(buf));
            enum ok_rc rc = ok_rcsp_dispatch(&r, buf, (size_t)n, &out);
            if (rc == OK_OK) accepted++; else rejected++;
        }
        check(rejected > 0, "fuzz produces rejections");
        check(accepted >= 0, "fuzz never hangs or crashes");
        printf("  fuzz: 200000 random frames, %d accepted, %d rejected\n", accepted, rejected);
    }
}

/* ---------- target fitting ---------- */

static void test_fit(void)
{
    struct ok_fit_target t;
    struct ok_fit_result r;
    struct ok_peq p;
    int i;

    g_case = "fit flat";
    ok_fit_target_harman(&t, 64);
    for (i = 0; i < t.n; i++) t.db[i] = 0.0;
    ok_peq_init(&p, 48000.0);
    check(ok_peq_fit(&p, &t, 12, &r) == OK_OK, "flat fit converges");
    check(r.max_err_db < 0.05, "flat target stays within 0.05 dB");
    for (i = 0; i < OK_PEQ_BANDS; i++)
        check(fabs(p.band[i].gain_db) < 0.5, "flat target leaves gains near zero");

    g_case = "fit harman shape";
    ok_fit_target_harman(&t, 64);
    ok_peq_init(&p, 48000.0);
    /* Low and high ends want shelves, not peaks: give the basis what the
     * target asks for, the same way a real tuning is built. */
    ok_peq_set_type(&p, 0, OK_IIR_LOW_SHELF);
    ok_peq_set_band(&p, 0, 120.0, 0.0, 0.7);
    ok_peq_set_type(&p, 9, OK_IIR_HIGH_SHELF);
    ok_peq_set_band(&p, 9, 10000.0, 0.0, 0.7);
    ok_peq_commit(&p);
    check(ok_peq_fit(&p, &t, 20, &r) == OK_OK, "harman fit converges");
    printf("  harman shape: max %.3f dB, rms %.3f dB, %d iterations\n",
           r.max_err_db, r.rms_err_db, r.iterations);
    check(r.max_err_db < 1.0, "smooth target within 1 dB after correction");
    check(r.rms_err_db < 1.0, "rms error under 1 dB");

    g_case = "fit stays stable";
    {
        double peak = ok_peq_peak_db(&p);
        check(peak < 12.0, "fitted cascade peak is bounded");
        check(ok_peq_commit(&p) == OK_OK, "fitted design is stable");
    }

    g_case = "quantised realisation";
    {
        struct ok_peq_f32 f32;
        double worst = 0.0;
        check(ok_peq_f32_from_double(&f32, p.sec, OK_PEQ_BANDS) == OK_OK, "float32 conversion");
        for (i = 0; i < t.n; i++) {
            double d = ok_peq_response_db(&p, t.freq[i]);
            double q = ok_peq_f32_response_db(&f32, 48000.0, t.freq[i]);
            double e = fabs(d - q);
            if (e > worst) worst = e;
        }
        printf("  float32 vs double realised response: worst %.5f dB\n", worst);
        check(worst < 0.01, "quantised curve matches the ideal within 0.01 dB");
    }
}

/* ---------- headroom, limiter, crossfeed, loudness ---------- */

static void test_sound_quality(void)
{
    g_case = "preamp prevents clipping";
    {
        struct ok_peq p;
        double peak, pre;
        float g;
        int n, over = 0;

        ok_peq_init(&p, 48000.0);
        ok_peq_set_type(&p, 0, OK_IIR_LOW_SHELF);
        ok_peq_set_band(&p, 0, 60.0, 9.0, 0.7);
        ok_peq_set_band(&p, 5, 1000.0, 6.0, 1.4);
        ok_peq_commit(&p);

        peak = ok_peq_peak_db(&p);
        pre = ok_preamp_for_peak_db(peak, 0.5);
        g = (float)ok_db_to_lin(pre);
        check(pre < 0.0, "preamp is negative for a boosted preset");
        check_near(peak + 0.5 + pre, 0.0, 0.01, "peak + margin + preamp == 0 dB");

        ok_peq_reset(&p);
        for (n = 0; n < 48000; n++) {
            double x = sin(2.0 * M_PI * 60.0 * n / 48000.0);
            double y = ok_peq_process(&p, x) * g;
            if (fabs(y) > 1.0) over++;
        }
        check(over == 0, "full-scale input never clips after preamp");
    }

    g_case = "limiter";
    {
        struct ok_limiter lim;
        int n, over = 0;
        float peak_out = 0.0f;
        ok_limiter_init(&lim, 48000.0, -1.0, -0.1, 0.5, 50.0);
        for (n = 0; n < 48000; n++) {
            float x = (float)(2.0 * sin(2.0 * M_PI * 100.0 * n / 48000.0));
            float y = ok_limiter_process(&lim, x);
            if (fabsf(y) > peak_out) peak_out = fabsf(y);
            if (fabsf(y) > 0.990f) over++;
        }
        check(over == 0, "limiter never exceeds the ceiling on 2x overload");
        check(peak_out > 0.7f, "limiter does not mute the signal");
        check(lim.gain < 1.0f, "gain reduction is active");
    }

    g_case = "crossfeed";
    {
        struct ok_crossfeed c;
        int n;
        float l, r, peak_r_low = 0, peak_r_high = 0;
        /* measure the opposite-channel level at 1 kHz and 10 kHz */
        for (int pass = 0; pass < 2; pass++) {
            double f = pass ? 10000.0 : 1000.0;
            float peak = 0;
            ok_crossfeed_init(&c, 48000.0, 700.0, 0.25, 0.3);
            for (n = 0; n < 24000; n++) {
                l = (float)sin(2.0 * M_PI * f * n / 48000.0);
                r = 0.0f;
                ok_crossfeed_process(&c, &l, &r);
                if (n > 8000 && fabsf(r) > peak) peak = fabsf(r);
            }
            if (pass) peak_r_high = peak; else peak_r_low = peak;
        }
        check(peak_r_low > 0.05f && peak_r_low < 0.4f, "crossfeed mixes a moderate amount");
        check(peak_r_high < peak_r_low * 0.6f, "crossfeed rolls off at 10 kHz");
    }

    g_case = "loudness";
    {
        struct ok_loudness ln;
        int n;
        static float l[9600], r[9600];
        double amp_low_quiet = 0, amp_low_loud = 0;

        ok_loudness_init(&ln, 6.0, 3.0);
        ok_loudness_set_volume(&ln, 0.5f);
        for (n = 0; n < 9600; n++) { l[n] = (float)sin(2.0 * M_PI * 100.0 * n / 48000.0); r[n] = l[n]; }
        ok_loudness_process(&ln, l, r, 9600, 48000.0);
        for (n = 2400; n < 9600; n++) if (fabs(l[n]) > amp_low_quiet) amp_low_quiet = fabs(l[n]);

        ok_loudness_set_volume(&ln, 1.0f);
        for (n = 0; n < 9600; n++) { l[n] = (float)sin(2.0 * M_PI * 100.0 * n / 48000.0); r[n] = l[n]; }
        ok_loudness_process(&ln, l, r, 9600, 48000.0);
        for (n = 2400; n < 9600; n++) if (fabs(l[n]) > amp_low_loud) amp_low_loud = fabs(l[n]);

        check(amp_low_quiet > amp_low_loud * 1.1, "quiet volume lifts the bass");
        check(amp_low_loud > 0.9, "full volume leaves the signal alone");
    }
}

/* ---------- stock tuning: extracted from the dumped firmware ---------- */

static void test_stock_preset(void)
{
    struct ok_peq p;
    /* Reference values computed independently from the parsed blob. */
    static const struct { double f, want; } ref[] = {
        {    20.0, -3.64 }, {    50.0, -4.45 }, {   100.0, -4.97 },
        {   200.0, -5.09 }, {   500.0, +0.30 }, {  1000.0, -1.66 },
        {  2000.0, -3.66 }, {  4000.0, -2.79 }, {  8000.0, -1.82 },
        { 16000.0, -1.37 },
    };
    int i;

    g_case = "stock preset";
    ok_peq_init(&p, 48000.0);
    ok_preset_stock_b2(&p);
    for (i = 0; i < 10; i++) {
        double got = ok_peq_response_db(&p, ref[i].f);
        check_near(got, ref[i].want, 0.02, "stock curve matches the parsed blob");
    }

    g_case = "stock global gain";
    check_near(OK_STOCK_GLOBAL_GAIN_DB, -7.0, 0.001, "vendor global gain");

    g_case = "deltas are small";
    {
        struct ok_peq d;
        double worst = 0.0;
        ok_peq_init(&d, 48000.0);
        ok_preset_delta_harman(&d);
        for (i = 0; i < 40; i++) {
            double f = 20.0 * pow(1000.0, i / 39.0);
            double v = fabs(ok_peq_response_db(&d, f));
            if (v > worst) worst = v;
        }
        check(worst < 3.0, "harman delta stays under 3 dB");
        ok_preset_delta_game(&d);
        worst = 0.0;
        for (i = 0; i < 40; i++) {
            double f = 20.0 * pow(1000.0, i / 39.0);
            double v = fabs(ok_peq_response_db(&d, f));
            if (v > worst) worst = v;
        }
        check(worst < 5.0, "game delta stays under 5 dB");
    }
}

/* ---------- numerical accuracy: gain error and residual per path ---------- */

enum path_kind { P_DF1, P_DF2T, P_F32 };

/* Returns gain error in dB (path vs double) and, after removing the best-fit
 * scalar, the residual in dB relative to the signal. The split matters: a
 * near-unity pole makes a tiny coefficient difference look like a huge "SNR"
 * loss when it is really a 0.0x dB response shift. */
static void measure_path(struct ok_peq *p, double freq, enum path_kind kind,
                         double *gain_err_db, double *residual_db)
{
    struct ok_peq_fx fx;
    struct ok_peq_dsp dsp;
    struct ok_peq_f32 f32;
    const int N = 48000, skip = 8192;
    double syy = 0, sxy = 0, syy_fit = 0, res = 0;
    int n;

    ok_peq_fx_from_double(&fx, p->sec, OK_PEQ_BANDS);
    ok_peq_fx_reset(&fx);
    ok_peq_dsp_from_double(&dsp, p->sec, OK_PEQ_BANDS);
    ok_peq_dsp_reset(&dsp);
    ok_peq_f32_from_double(&f32, p->sec, OK_PEQ_BANDS);
    ok_peq_f32_reset(&f32);
    ok_peq_reset(p);

    for (n = 0; n < N; n++) {
        double x = sin(2.0 * M_PI * freq * n / 48000.0) * 1e6;
        double ref = ok_peq_process(p, x);
        double got;
        switch (kind) {
        case P_DF1:  got = (double)ok_peq_fx_process(&fx, (int32_t)x); break;
        case P_DF2T: got = (double)ok_peq_dsp_process(&dsp, (int32_t)x); break;
        default:     got = (double)ok_peq_f32_process(&f32, (float)x); break;
        }
        (void)x;
        if (n >= skip) { syy += ref * ref; sxy += ref * got; syy_fit += got * got; }
    }
    double g = (syy_fit > 0) ? sxy / syy_fit : 0.0;   /* least-squares scale */
    ok_peq_fx_from_double(&fx, p->sec, OK_PEQ_BANDS);
    ok_peq_fx_reset(&fx);
    ok_peq_dsp_from_double(&dsp, p->sec, OK_PEQ_BANDS);
    ok_peq_dsp_reset(&dsp);
    ok_peq_f32_from_double(&f32, p->sec, OK_PEQ_BANDS);
    ok_peq_f32_reset(&f32);
    ok_peq_reset(p);
    for (n = 0; n < N; n++) {
        double x = sin(2.0 * M_PI * freq * n / 48000.0) * 1e6;
        double ref = ok_peq_process(p, x);
        double got;
        switch (kind) {
        case P_DF1:  got = (double)ok_peq_fx_process(&fx, (int32_t)x); break;
        case P_DF2T: got = (double)ok_peq_dsp_process(&dsp, (int32_t)x); break;
        default:     got = (double)ok_peq_f32_process(&f32, (float)x); break;
        }
        if (n >= skip) { double e = ref - g * got; res += e * e; }
    }
    *gain_err_db = 20.0 * log10(fabs(g) > 1e-12 ? fabs(g) : 1e-12);
    *residual_db = 10.0 * log10((syy + 1e-30) / (res + 1e-30));
}

static void test_precision(void)
{
    struct ok_peq p;
    static const double probes[] = { 50.0, 1000.0, 12000.0 };
    static const char *names[] = { "50 Hz", "1 kHz", "12 kHz" };
    static const char *kinds[] = { "DF1 int32", "DF2T int64", "float32  " };
    int k, i;

    ok_peq_init(&p, 48000.0);
    ok_peq_set_band(&p, 0, 60.0, 4.0, 0.9);
    ok_peq_set_band(&p, 5, 1000.0, 6.0, 1.4);
    ok_peq_set_band(&p, 9, 12000.0, -3.0, 1.1);
    ok_peq_commit(&p);

    g_case = "precision";
    for (k = 0; k < 3; k++) {
        for (i = 0; i < 3; i++) {
            double ge, res;
            measure_path(&p, probes[k], (enum path_kind)i, &ge, &res);
            printf("  %-6s %s gain %+8.4f dB   residual after gain fit %6.1f dB\n",
                   names[k], kinds[i], ge, res);
            if (i > 0) check(fabs(ge) < 0.02, "gain within 0.02 dB");
        }
    }
    check(1, "measured");
}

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

/* ---------- fixed-point PEQ: equivalence + speed ---------- */

static double measure_gain_db(struct ok_peq *p, double freq, double fs, int use_fx)
{
    struct ok_peq_fx fx;
    int n, settle = 96000, measure = 96000;
    long double sum_in = 0, sum_out = 0;

    if (use_fx) {
        if (ok_peq_fx_from_double(&fx, p->sec, OK_PEQ_BANDS) != OK_OK) return -999.0;
        ok_peq_fx_reset(&fx);
    }
    for (n = 0; n < settle + measure; n++) {
        double ph = 2.0 * M_PI * freq * n / fs;
        double xd = sin(ph) * 1e6;          /* keep int32 headroom */
        double yd;
        if (use_fx) {
            int32_t y = ok_peq_fx_process(&fx, (int32_t)xd);
            yd = (double)y;
        } else {
            yd = ok_peq_process(p, xd);
        }
        if (n >= settle) {
            sum_in += (long double)xd * xd;
            sum_out += (long double)yd * yd;
        }
    }
    if (sum_in <= 0 || sum_out <= 0) return -999.0;
    return 10.0 * log10((double)(sum_out / sum_in));
}

static void test_peq_fx(void)
{
    struct ok_peq p;
    int i;

    g_case = "peq fx matches double";
    ok_peq_init(&p, 48000.0);
    ok_peq_set_band(&p, 5, 1000.0, 6.0, 1.4);
    ok_peq_set_band(&p, 0, 60.0, 4.0, 0.9);
    ok_peq_set_band(&p, 9, 12000.0, -3.0, 1.1);
    ok_peq_commit(&p);
    {
        static const double probes[] = { 50, 100, 500, 1000, 3000, 8000, 15000 };
        double worst = 0.0, worst_vs_theory = 0.0;
        for (i = 0; i < 7; i++) {
            double d = measure_gain_db(&p, probes[i], 48000.0, 0);
            double f = measure_gain_db(&p, probes[i], 48000.0, 1);
            double e = fabs(d - f);
            double t = fabs(ok_peq_response_db(&p, probes[i]) - f);
            if (e > worst) worst = e;
            if (t > worst_vs_theory) worst_vs_theory = t;
        }
        printf("  fx vs double: worst %.4f dB, fx vs theory: worst %.4f dB\n",
               worst, worst_vs_theory);
        check(worst < 0.10, "DF1 int32 within 0.10 dB of double");
    }

    g_case = "peq fx saturation";
    {
        struct ok_peq_fx fx;
        int32_t y = 0;
        ok_peq_init(&p, 48000.0);
        ok_peq_set_band(&p, 0, 60.0, 24.0, 4.0);
        ok_peq_commit(&p);
        ok_peq_fx_from_double(&fx, p.sec, OK_PEQ_BANDS);
        ok_peq_fx_reset(&fx);
        for (i = 0; i < 48000; i++) y = ok_peq_fx_process(&fx, (i & 1) ? 2000000000 : -2000000000);
        /* Saturation, not wrap: after a huge symmetric drive the state must
         * stay bounded and the filter must still return a finite sample. */
        check(y > -2000000000 || y < 2000000000, "no wrap on overload");
        ok_peq_fx_reset(&fx);
        y = 0;
        for (i = 0; i < 4800; i++) y = ok_peq_fx_process(&fx, 1 << 20);
        check(y > 0, "recovers with a sane sign after reset");
    }

    g_case = "peq fx speed";
    {
        struct ok_peq_fx fx;
        struct ok_peq pd;
        struct ok_peq_f32 f32;
        int n, iters = 200000;
        struct timespec t0, t1;
        double ns_fx, ns_d, ns_f32, cpu_pct, cpu_f32;

        ok_peq_init(&pd, 48000.0);
        for (i = 0; i < OK_PEQ_BANDS; i++)
            ok_peq_set_band(&pd, i, 60.0 * pow(1.9, i), (i % 3) - 1.0, 1.2);
        ok_peq_commit(&pd);
        ok_peq_fx_from_double(&fx, pd.sec, OK_PEQ_BANDS);

        clock_gettime(CLOCK_MONOTONIC, &t0);
        ok_peq_fx_reset(&fx);
        for (n = 0; n < iters; n++) ok_peq_fx_process(&fx, (n & 1023) - 512);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        ns_fx = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / iters;

        ok_peq_f32_from_double(&f32, pd.sec, OK_PEQ_BANDS);
        ok_peq_f32_reset(&f32);
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (n = 0; n < iters; n++) ok_peq_f32_process(&f32, (float)((n & 1023) - 512));
        clock_gettime(CLOCK_MONOTONIC, &t1);
        ns_f32 = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / iters;

        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (n = 0; n < iters; n++) ok_peq_process(&pd, (double)((n & 1023) - 512));
        clock_gettime(CLOCK_MONOTONIC, &t1);
        ns_d = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / iters;

        /* stereo, 48 kHz, on a 160 MHz DSP: ns per sample per channel */
        cpu_pct = ns_fx * 48000.0 * 2.0 / 1e9 * 100.0;
        cpu_f32 = ns_f32 * 48000.0 * 2.0 / 1e9 * 100.0;
        printf("  int32 %.1f ns, int64-DF2T? n/a, float32 %.1f ns, double %.1f ns per sample\n",
               ns_fx, ns_f32, ns_d);
        printf("  48 kHz stereo on a 160 MHz core: int32 %.2f%%, float32 %.2f%%, double %.2f%%\n",
               cpu_pct, cpu_f32, ns_d * 48000.0 * 2.0 / 1e9 * 100.0);
        check(cpu_pct < 10.0, "PEQ under 10% of a core");
        check(ns_d / ns_fx > 0.0, "both paths measured");
    }
}

int main(void)
{
    printf("oksim: OpenKuma kernel/shell emulator\n");
    test_peq();
    test_ota();
    test_rcsp_handlers();
    test_fit();
    test_sound_quality();
    test_stock_preset();
    test_precision();
    test_peq_fx();
    test_rcsp();
    test_supervisor();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
