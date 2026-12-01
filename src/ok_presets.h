/* Factory presets.
 *
 * The stock B2 tuning was extracted from the dumped firmware image: the
 * equaliser blob at 0xd1403 in stock.bin holds nine peaking sections plus a
 * -7.0 dB global gain. That curve is the vendor's correction for this driver,
 * so it is the correct *baseline*: user presets are deltas on top of it, not
 * replacements. Replacing it would apply a second, unrelated correction.
 *
 * Reference response, measured from the parsed blob (48 kHz, relative to the
 * 500 Hz point), is asserted in oksim.
 */
#ifndef OK_PRESETS_H
#define OK_PRESETS_H

#include "ok_peq.h"

/* Vendor correction from the stock image, 9 sections, global gain -7.0 dB. */
void ok_preset_stock_b2(struct ok_peq *p);

/* Deltas on top of the stock curve. */
void ok_preset_delta_harman(struct ok_peq *p);
void ok_preset_delta_game(struct ok_peq *p);

/* Global gain the vendor applied (dB), applied separately from the sections. */
#define OK_STOCK_GLOBAL_GAIN_DB (-7.0)

#endif
