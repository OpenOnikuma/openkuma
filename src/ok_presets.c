#include "ok_presets.h"

/* Parsed verbatim from stock.bin (entry eq_cfg_hw at 0xd1403, payload at
 * +0x20, segment table at +163). Fields: freq Hz, gain dB, Q. */
static const struct { double f, g, q; } stock_b2[9] = {
    {   24.0, -3.45, 0.70 },
    {   70.0, -3.27, 1.00 },
    {  157.0, -3.19, 0.70 },
    {  276.0, -4.66, 2.00 },
    {  501.0, +2.10, 2.00 },
    { 2003.0, -3.00, 0.70 },
    { 3704.0, -1.00, 0.70 },
    { 8440.0, -1.00, 0.70 },
    {18104.0, -1.30, 0.70 },
};

void ok_preset_stock_b2(struct ok_peq *p)
{
    int i;
    ok_peq_init(p, p->fs);
    for (i = 0; i < 9; i++)
        ok_peq_set_band(p, i, stock_b2[i].f, stock_b2[i].g, stock_b2[i].q);
    /* band 9 stays at 0 dB: the vendor used 9 of the 10 available sections. */
    ok_peq_commit(p);
}

/* Harman-style delta, expressed as a correction relative to the stock curve
 * rather than as an absolute target. Small numbers on purpose: the stock
 * curve already does the heavy lifting. */
void ok_preset_delta_harman(struct ok_peq *p)
{
    static const double g[OK_PEQ_BANDS] = { 2.5, 1.5, 0.0, -0.5, 0.0, 0.0, 0.0, 0.5, 0.5, 0.0 };
    int i;
    ok_peq_init(p, p->fs);
    for (i = 0; i < OK_PEQ_BANDS; i++) p->band[i].gain_db = g[i];
    ok_peq_commit(p);
}

/* Game delta: sub lift and cue-band lift over the stock baseline. */
void ok_preset_delta_game(struct ok_peq *p)
{
    static const double g[OK_PEQ_BANDS] = { 3.5, 2.5, 0.0, -1.0, -0.5, 0.0, 1.5, 1.5, 0.5, -1.0 };
    int i;
    ok_peq_init(p, p->fs);
    for (i = 0; i < OK_PEQ_BANDS; i++) p->band[i].gain_db = g[i];
    ok_peq_commit(p);
}
