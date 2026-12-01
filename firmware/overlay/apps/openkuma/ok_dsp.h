/* Headroom, limiter, crossfeed and loudness: the sound-quality features that
 * live on the headset and are driven from the app.
 *
 * Ordering in the chain (matches the firmware's intent):
 *   input -> preamp -> PEQ -> loudness -> crossfeed -> limiter -> DAC
 *
 * The preamp is not a user knob in normal use: it is computed from the
 * realised PEQ response so a boosted preset can never clip. That is the
 * "accidental distortion" fix: boost without headroom is the usual cause of
 * crackle on bass-heavy tracks, and it is avoidable by arithmetic rather than
 * by asking the user to turn the volume down.
 */
#ifndef OK_DSP_H
#define OK_DSP_H

#include "ok_types.h"
#include "ok_peq.h"
#include <stdint.h>

/* ---- preamp / headroom ---- */

/* Preamp in dB that guarantees no clipping for full-scale input:
 * -(peak of the PEQ cascade) - margin. Returns a value <= 0. */
double ok_preamp_for_peak_db(double peq_peak_db, double margin_db);
float ok_db_to_lin(double db);

/* ---- limiter ---- */

struct ok_limiter {
    float threshold;     /* linear, e.g. 0.891 = -1 dBFS */
    float attack_coef;   /* per-sample smoothing, 0..1 */
    float release_coef;
    float gain;          /* current gain reduction, 0..1 */
    float ceiling;       /* hard clip after the limiter, linear */
    float last_peak;     /* for tests/introspection */
};

void ok_limiter_init(struct ok_limiter *l, double fs, double threshold_db,
                     double ceiling_db, double attack_ms, double release_ms);
float ok_limiter_process(struct ok_limiter *l, float x);
float ok_limiter_stereo(struct ok_limiter *l, float l_in, float r_in, float *r_out);

/* ---- crossfeed ---- */

struct ok_crossfeed {
    float mix;           /* 0..1, amount of the opposite channel */
    float lp_z;          /* one-pole low-pass state */
    float lp_coef;       /* derived from cutoff */
    float delay[32];     /* small integer delay line, shared per channel */
    int delay_idx;
    int delay_len;
};

void ok_crossfeed_init(struct ok_crossfeed *c, double fs, double cutoff_hz,
                       double mix, double delay_ms);
/* Stereo in-place: each channel gets a delayed, low-passed copy of the other. */
void ok_crossfeed_process(struct ok_crossfeed *c, float *l, float *r);

/* ---- loudness ---- */

struct ok_loudness {
    float max_low_db;    /* at volume 0 */
    float max_high_db;
    float low_db;        /* current, updated by set_volume */
    float high_db;
    float volume;        /* 0..1 */
    struct ok_peq pl, pr;/* designed once per volume change, not per block */
    int designed;
};

void ok_loudness_init(struct ok_loudness *ln, double max_low_db, double max_high_db);
/* volume 0 = quiet, 1 = full. Compensation fades out as volume rises. */
void ok_loudness_set_volume(struct ok_loudness *ln, float volume);
/* Applies the cached tilt. Coefficients are designed in set_volume, so this
 * is a plain biquad pass with no transcendentals in the audio path. */
void ok_loudness_process(struct ok_loudness *ln, float *l, float *r, int n, double fs);

#endif
