/* 10-band peaking PEQ, fixed point on the DSP side, double on the host.
 * Same formulas both sides: RBJ cookbook peaking EQ, normalised by a0. */
#ifndef OK_PEQ_H
#define OK_PEQ_H

#include "ok_types.h"

#define OK_PEQ_BANDS 10

struct ok_biquad {
    double b0, b1, b2, a1, a2;
};

enum ok_iir_type {
    OK_IIR_PEAK = 0,
    OK_IIR_LOW_SHELF = 1,
    OK_IIR_HIGH_SHELF = 2,
    OK_IIR_HIGH_PASS = 3,
    OK_IIR_LOW_PASS = 4,
};

struct ok_peq_band {
    double freq_hz;
    double gain_db;
    double q;
    enum ok_iir_type type;
};

struct ok_peq {
    struct ok_peq_band band[OK_PEQ_BANDS];
    struct ok_biquad sec[OK_PEQ_BANDS];
    double z1[OK_PEQ_BANDS], z2[OK_PEQ_BANDS];   /* per-instance state */
    int nbands;
    double fs;
};

void ok_peq_reset(struct ok_peq *p);

void ok_peq_init(struct ok_peq *p, double sample_rate);
enum ok_rc ok_peq_set_band(struct ok_peq *p, int idx, double freq_hz, double gain_db, double q);
enum ok_rc ok_peq_set_type(struct ok_peq *p, int idx, enum ok_iir_type type);

/* Peak of the realised cascade across 20 Hz..20 kHz, in dB. Used to set the
 * preamp so a boosted preset cannot clip. */
double ok_peq_peak_db(struct ok_peq *p);
/* Recompute all coefficients. Returns OK_E_INVAL for an unstable section. */
enum ok_rc ok_peq_commit(struct ok_peq *p);

/* Direct form I, one sample. */
double ok_peq_process(struct ok_peq *p, double x);

/* Magnitude response in dB at a frequency: the measurement hook we validate
 * against, and what the app draws in the EQ curve. */
double ok_peq_response_db(struct ok_peq *p, double freq_hz);

/* Preset helpers. Both are plain PEQ targets, not magic. */
void ok_peq_preset_flat(struct ok_peq *p);
void ok_peq_preset_harman(struct ok_peq *p);
void ok_peq_preset_game(struct ok_peq *p);

#endif
