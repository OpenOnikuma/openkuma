/* RCSP command handlers for the OpenKuma layer.
 *
 * Each handler validates and clamps its arguments, then mutates only its own
 * module state. Nothing here can touch the core, block, or allocate.
 *
 * Payload layout (little endian, as the app sends it):
 *   EQ_SET_BAND : band u8, type u8, freq_hz u32, gain_db i16 (Q8), q u16 (Q8)
 *   EQ_PRESET   : preset u8   (0 stock, 1 harman delta, 2 game delta)
 *   PREAMP      : mode u8 (0 auto, 1 manual), gain_db i16 (Q8)
 *   LIMITER     : threshold_db i16 (Q8), ceiling_db i16 (Q8),
 *                 attack_ms u16 (Q8), release_ms u16 (Q8)
 *   CROSSFEED   : mix u16 (Q16), cutoff_hz u16, delay_us u16
 *   LOUDNESS    : low_db i16 (Q8), high_db i16 (Q8), volume u16 (Q16)
 *   BALANCE     : left_db i16 (Q8), right_db i16 (Q8)
 *   MONO        : on u8
 *   DRC         : on u8
 */
#include "ok_rcsp.h"
#include "ok_peq.h"
#include "ok_presets.h"
#include "ok_dsp.h"
#include "ok_types.h"
#include "ok_app_audio.h"
#include <math.h>
#include <string.h>

struct ok_audio_state {
    struct ok_peq eq;
    struct ok_limiter lim;
    struct ok_crossfeed xf;
    struct ok_loudness ln;
    float balance_l, balance_r;
    int mono;
    int drc_on;
    double preamp_db;
    int preamp_auto;
    double fs;
};

static struct ok_audio_state g_audio = { .fs = 48000.0, .preamp_auto = 1 };

static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static double q8_to_db(int v) { return v / 256.0; }
static double q16_to_unit(int v) { return v / 65535.0; }

static enum ok_rc h_ping(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx;
    if (req->len != 0) return OK_E_INVAL;
    if (resp) { resp->type = req->type; resp->seq = req->seq; resp->len = 1; resp->payload[0] = 0x4B; }
    return OK_OK;
}

static enum ok_rc h_dev_info(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx;
    if (req->len != 0 || !resp) return OK_E_INVAL;
    resp->type = req->type;
    resp->seq = req->seq;
    resp->len = 6;   /* + version string appended below */
    resp->payload[0] = 1;                       /* api version */
    resp->payload[1] = (uint8_t)g_audio.eq.nbands;
    resp->payload[2] = (uint8_t)(g_audio.preamp_auto ? 1 : 0);
    resp->payload[3] = (uint8_t)(g_audio.mono ? 1 : 0);
    resp->payload[4] = (uint8_t)(g_audio.drc_on ? 1 : 0);
    {
        extern const char *ok_app_version(void);
        const char *v = ok_app_version();
        int i = 0;
        resp->payload[5] = 0;
        /* Copy the version at runtime: it is also the build stamp, so it must
         * not be foldable away by the optimiser. */
        while (v[i] && resp->len < OK_RCSP_MAX_PAYLOAD) {
            resp->payload[resp->len++] = (uint8_t)v[i++];
        }
    }
    return OK_OK;
}

static enum ok_rc h_eq_band(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 10) return OK_E_INVAL;
    uint8_t band = req->payload[0];
    uint8_t type = req->payload[1];
    int freq = (int)(req->payload[2] | (req->payload[3] << 8) | (req->payload[4] << 16) | (req->payload[5] << 24));
    int gain_q8 = (int16_t)(req->payload[6] | (req->payload[7] << 8));
    int q_q8 = (int16_t)(req->payload[8] | (req->payload[9] << 8));

    if (band >= OK_PEQ_BANDS) return OK_E_INVAL;
    if (type > OK_IIR_LOW_PASS) return OK_E_INVAL;
    freq = clamp_int(freq, 20, (int)(g_audio.fs * 0.45));
    double q = q_q8 / 256.0;
    if (q < 0.1) q = 0.1;
    if (q > 20.0) q = 20.0;
    double gain = q8_to_db(gain_q8);
    if (gain > 24.0) gain = 24.0;
    if (gain < -24.0) gain = -24.0;

    if (ok_peq_set_type(&g_audio.eq, band, (enum ok_iir_type)type) != OK_OK) return OK_E_INVAL;
    if (ok_peq_set_band(&g_audio.eq, band, freq, gain, q) != OK_OK) return OK_E_INVAL;
    if (ok_peq_commit(&g_audio.eq) != OK_OK) return OK_E_INVAL;
    return OK_OK;
}

static enum ok_rc h_eq_preset(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 1) return OK_E_INVAL;
    switch (req->payload[0]) {
    case 0: ok_preset_stock_b2(&g_audio.eq); break;
    case 1: ok_preset_delta_harman(&g_audio.eq); break;
    case 2: ok_preset_delta_game(&g_audio.eq); break;
    default: return OK_E_INVAL;
    }
    return OK_OK;
}

/* Returns the curve as 32 points, dB in Q4 (int16), 20 Hz..20 kHz log-spaced. */
static enum ok_rc h_eq_curve(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx;
    if (!resp) return OK_E_INVAL;
    resp->type = req->type;
    resp->seq = req->seq;
    resp->len = 64;
    static const double curve_freq[32] = {
        20, 26, 34, 44, 58, 76, 100, 131, 172, 226, 297, 390, 512, 672, 883,
        1160, 1523, 2000, 2627, 3450, 4531, 5951, 7818, 10269, 13488, 17716,
        23269, 30563, 40142, 52727, 69253, 90965
    };
    for (int i = 0; i < 32; i++) {
        double f = curve_freq[i];
        double db = ok_peq_response_db(&g_audio.eq, f);
        if (db > 60) db = 60;
        if (db < -60) db = -60;
        int v = (int)(db * 16.0);
        resp->payload[2 * i] = (uint8_t)(v & 0xff);
        resp->payload[2 * i + 1] = (uint8_t)((v >> 8) & 0xff);
    }
    return OK_OK;
}

static enum ok_rc h_preamp(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 3) return OK_E_INVAL;
    g_audio.preamp_auto = req->payload[0] ? 0 : 1;
    double g = q8_to_db((int16_t)(req->payload[1] | (req->payload[2] << 8)));
    if (g > 0.0) g = 0.0;
    if (g < -24.0) g = -24.0;
    g_audio.preamp_db = g_audio.preamp_auto
        ? ok_preamp_for_peak_db(ok_peq_peak_db(&g_audio.eq), 0.5)
        : g;
    return OK_OK;
}

static enum ok_rc h_limiter(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 8) return OK_E_INVAL;
    double th = q8_to_db((int16_t)(req->payload[0] | (req->payload[1] << 8)));
    double ce = q8_to_db((int16_t)(req->payload[2] | (req->payload[3] << 8)));
    double at = (req->payload[4] | (req->payload[5] << 8)) / 256.0;
    double re = (req->payload[6] | (req->payload[7] << 8)) / 256.0;
    if (th > 0.0) th = 0.0;
    if (th < -20.0) th = -20.0;
    if (ce > 0.0) ce = 0.0;
    if (ce < -6.0) ce = -6.0;
    if (at < 0.1) at = 0.1;
    if (at > 50.0) at = 50.0;
    if (re < 5.0) re = 5.0;
    if (re > 1000.0) re = 1000.0;
    ok_limiter_init(&g_audio.lim, g_audio.fs, th, ce, at, re);
    return OK_OK;
}

static enum ok_rc h_crossfeed(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 6) return OK_E_INVAL;
    double mix = q16_to_unit(req->payload[0] | (req->payload[1] << 8));
    int cutoff = req->payload[2] | (req->payload[3] << 8);
    int delay_us = req->payload[4] | (req->payload[5] << 8);
    cutoff = clamp_int(cutoff, 400, 2000);
    if (delay_us > 1000) delay_us = 1000;
    ok_crossfeed_init(&g_audio.xf, g_audio.fs, cutoff, mix, delay_us / 1000.0);
    return OK_OK;
}

static enum ok_rc h_loudness(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 6) return OK_E_INVAL;
    double lo = q8_to_db((int16_t)(req->payload[0] | (req->payload[1] << 8)));
    double hi = q8_to_db((int16_t)(req->payload[2] | (req->payload[3] << 8)));
    double vol = q16_to_unit(req->payload[4] | (req->payload[5] << 8));
    if (lo > 12.0) lo = 12.0;
    if (lo < 0.0) lo = 0.0;
    if (hi > 6.0) hi = 6.0;
    if (hi < 0.0) hi = 0.0;
    ok_loudness_init(&g_audio.ln, lo, hi);
    ok_loudness_set_volume(&g_audio.ln, (float)vol);
    return OK_OK;
}

static enum ok_rc h_balance(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 4) return OK_E_INVAL;
    double l = q8_to_db((int16_t)(req->payload[0] | (req->payload[1] << 8)));
    double r = q8_to_db((int16_t)(req->payload[2] | (req->payload[3] << 8)));
    if (l > 12) l = 12;
    if (l < -12) l = -12;
    if (r > 12) r = 12;
    if (r < -12) r = -12;
    g_audio.balance_l = (float)ok_db_to_lin(l);
    g_audio.balance_r = (float)ok_db_to_lin(r);
    return OK_OK;
}

static enum ok_rc h_mono(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 1) return OK_E_INVAL;
    g_audio.mono = req->payload[0] ? 1 : 0;
    return OK_OK;
}

static enum ok_rc h_drc(struct ok_frame *req, struct ok_frame *resp, void *ctx)
{
    (void)ctx; (void)resp;
    if (req->len != 1) return OK_E_INVAL;
    g_audio.drc_on = req->payload[0] ? 1 : 0;
    return OK_OK;
}

void ok_audio_state_init(double fs)
{
    memset(&g_audio, 0, sizeof(g_audio));
    g_audio.fs = fs > 0 ? fs : 48000.0;
    ok_peq_init(&g_audio.eq, g_audio.fs);
    ok_preset_stock_b2(&g_audio.eq);
    ok_limiter_init(&g_audio.lim, g_audio.fs, -1.0, -0.1, 0.5, 50.0);
    ok_crossfeed_init(&g_audio.xf, g_audio.fs, 700.0, 0.25, 0.3);
    ok_loudness_init(&g_audio.ln, 6.0, 3.0);
    ok_loudness_set_volume(&g_audio.ln, 1.0f);
    g_audio.balance_l = g_audio.balance_r = 1.0f;
    g_audio.preamp_auto = 1;
    g_audio.preamp_db = ok_preamp_for_peak_db(ok_peq_peak_db(&g_audio.eq), 0.5);
}

int ok_audio_process_block(float *l, float *r, int frames)
{
    int i;
    if (!l || !r || frames <= 0) return OK_E_INVAL;
    if (g_audio.fs <= 0) return OK_E_UNAVAILABLE;

    float pre = (float)ok_db_to_lin(g_audio.preamp_db);
    for (i = 0; i < frames; i++) { l[i] *= pre; r[i] *= pre; }

    for (i = 0; i < frames; i++) {
        l[i] = (float)ok_peq_process(&g_audio.eq, l[i]);
        r[i] = (float)ok_peq_process(&g_audio.eq, r[i]);
    }

    ok_loudness_process(&g_audio.ln, l, r, frames, g_audio.fs);

    for (i = 0; i < frames; i++) ok_crossfeed_process(&g_audio.xf, &l[i], &r[i]);

    for (i = 0; i < frames; i++) {
        float rr;
        l[i] = ok_limiter_stereo(&g_audio.lim, l[i], r[i], &rr);
        r[i] = rr;
    }

    for (i = 0; i < frames; i++) {
        l[i] *= g_audio.balance_l;
        r[i] *= g_audio.balance_r;
    }

    if (g_audio.mono) {
        for (i = 0; i < frames; i++) {
            float m = 0.5f * (l[i] + r[i]);
            l[i] = m;
            r[i] = m;
        }
    }
    return OK_OK;
}

void ok_app_rcsp_register(struct ok_rcsp *r)
{
    ok_rcsp_bind(r, OK_CMD_PING, h_ping);
    ok_rcsp_bind(r, OK_CMD_DEV_INFO, h_dev_info);
    ok_rcsp_bind(r, OK_CMD_EQ_SET_BAND, h_eq_band);
    ok_rcsp_bind(r, OK_CMD_EQ_PRESET, h_eq_preset);
    ok_rcsp_bind(r, OK_CMD_EQ_GET_CURVE, h_eq_curve);
    ok_rcsp_bind(r, OK_CMD_PREAMP, h_preamp);
    ok_rcsp_bind(r, OK_CMD_LIMITER, h_limiter);
    ok_rcsp_bind(r, OK_CMD_CROSSFEED, h_crossfeed);
    ok_rcsp_bind(r, OK_CMD_LOUDNESS, h_loudness);
    ok_rcsp_bind(r, OK_CMD_BALANCE, h_balance);
    ok_rcsp_bind(r, OK_CMD_MONO, h_mono);
    ok_rcsp_bind(r, OK_CMD_DRC, h_drc);
}

struct ok_audio_state *ok_app_audio(void) { return &g_audio; }
double ok_app_audio_preamp_db(void) { return g_audio.preamp_db; }
double ok_app_audio_loudness_low_db(void) { return g_audio.ln.low_db; }
