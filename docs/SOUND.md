# Sound: what the stock firmware actually does, and what we do on top

## We have the factory tuning

Yes — the stock equaliser is in the dump, not guessed. `stock.bin`, entry
`eq_cfg_hw` at `0xd1403` (payload `+0x20`, segment table `+163`), nine peaking
sections and a **−7.0 dB global gain**:

| # | Freq | Gain | Q |
|---:|---:|---:|---:|
| 0 | 24 Hz | −3.45 dB | 0.70 |
| 1 | 70 Hz | −3.27 dB | 1.00 |
| 2 | 157 Hz | −3.19 dB | 0.70 |
| 3 | 276 Hz | −4.66 dB | 2.00 |
| 4 | 501 Hz | +2.10 dB | 2.00 |
| 5 | 2003 Hz | −3.00 dB | 0.70 |
| 6 | 3704 Hz | −1.00 dB | 0.70 |
| 7 | 8440 Hz | −1.00 dB | 0.70 |
| 8 | 18104 Hz | −1.30 dB | 0.70 |

Resulting shape, computed from those coefficients at 48 kHz:

| Hz | 20 | 50 | 100 | 200 | 500 | 1k | 2k | 4k | 8k | 16k |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| dB | −3.64 | −4.45 | −4.97 | −5.09 | +0.30 | −1.66 | −3.66 | −2.79 | −1.82 | −1.37 |

Max deviation 6.72 dB at 270 Hz; RMS deviation from flat 2.05 dB. All nine
sections are `BAND_PASS` (peaking), so there are no shelves: this is a broad
sculpting, not a bass boost.

For comparison, the SDK's own `eq_cfg_hw.bin` is nine bands at **0.00 dB** — a
flat placeholder. So the stock tuning is vendor work that only exists inside the
device, and we now have it as data (`src/ok_presets.c`, asserted against the
parsed blob in `oksim`).

## What this means for "best sound"

The curve dips ~5 dB below 200 Hz and ~3 dB around 2 kHz relative to 500 Hz. A
consumer headphone usually measures the opposite (bass lift, treble lift), which
means this EQ is most likely a **correction for the driver**, not a voicing.
Without a measurement rig we cannot prove which, and the difference matters:

* if it is driver correction, replacing it with a flat/Harman curve applies a
  second, unrelated correction and *makes the sound worse*;
* if it is voicing, a user preset can replace it freely.

The defensible default, therefore: **keep the stock curve as the baseline** and
express every user preset as a delta on top. That is what `ok_presets.c` does
(`ok_preset_stock_b2` + `ok_preset_delta_harman` / `ok_preset_delta_game`,
each ≤ 5 dB).

## What the targets are, and their provenance

* Harman over-ear target — S. Olive and T. Welti, "Listener Preferences for
  In-Room Loudspeaker and Headphone Target Responses", AES Convention, 2013.
  Population preference, derived on a specific rig; it is a starting point, not
  a truth about one unit.
* Diffuse-field reference — ISO 11904-1 (MIRE technique) and IEC 60268-7 for
  headphone measurement. These define *how* to measure, not what to target.
* Per-unit correction — only possible with a rig (miniDSP EARS, GRAS 43AG) and
  a per-unit sweep. Not available, so not claimed.

What we can do without a rig, and do:

1. Preserve the vendor correction (above).
2. Give bounded deltas with a stated maximum boost, so no preset can drive the
   driver into distortion: our deltas stay ≤ 5 dB, and the DRC/limiter catches
   the sum.
3. Verify numerically, not by ear: every preset is checked in `oksim` against
   its own coefficients (`ok_peq_response_db`) so the app, the firmware and the
   docs cannot drift apart.

## Numerics

See `docs/PRECISION.md`. Short version: float32 DF2T in the audio path
(≤ 0.004 dB gain error, 95 dB residual), double in design and verification,
int64 DF2T available for the low-bass band where it is 15 dB better.

## What is still missing

* A measurement of the actual driver. Until then, "per-unit accuracy" is a
  procedure, not a result.
* The stock curve's own measurement conditions (sample rate, whether it was
  measured on a rig or tuned by ear) are unknown. We reproduce the filter, not
  the intent behind it.
