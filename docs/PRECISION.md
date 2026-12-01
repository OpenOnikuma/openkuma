# Numerics: what precision we actually run, and why

`src/oksim` is the reference simulator: it runs the real DSP code against a
double-precision model of the same filter and reports two separate numbers.
They are separate because they mean different things.

* **gain error, dB** — systematic response shift. Audible if it exceeds ~0.1 dB
  (the threshold where an A/B against a reference becomes reliably detectable).
* **residual after gain fit, dB** — everything that is *not* a level shift:
  rounding noise, distortion from state quantization. This is what matters for
  "does the filter add hiss".

Conflating them is how a 0.07 dB response shift gets reported as "31 dB SNR".

## Measured (host x86-64, `make -C src test`)

Filter: 10 bands, +4 dB @ 60 Hz Q 0.9, +6 dB @ 1 kHz Q 1.4, −3 dB @ 12 kHz Q 1.1.
Test tone 1e6 full scale, 48 kHz, 1 s, first 8192 samples skipped.

| Probe | Path | Gain error | Residual |
|---|---|---:|---:|
| 50 Hz | DF1 int32 | **−0.0754 dB** | 31.8 dB |
| 50 Hz | DF2T int64 | +0.0004 dB | **74.4 dB** |
| 50 Hz | float32 | +0.0036 dB | 59.5 dB |
| 1 kHz | DF1 int32 | −0.0013 dB | 37.8 dB |
| 1 kHz | DF2T int64 | −0.0000 dB | 73.1 dB |
| 1 kHz | float32 | −0.0000 dB | **95.6 dB** |
| 12 kHz | DF1 int32 | −0.0166 dB | 27.2 dB |
| 12 kHz | DF2T int64 | −0.0001 dB | 51.3 dB |
| 12 kHz | float32 | −0.0000 dB | **94.6 dB** |

Cost per sample for the same 10-band chain (host, 10 bands, one channel):

| Path | ns/sample | 48 kHz stereo on one 160 MHz core |
|---|---:|---:|
| int32 DF1 | 49.0 | 0.47 % |
| float32 DF2T | 22.0 | 0.21 % |
| double DF2T (reference) | 20.8 | 0.20 % |

Host x86 is not the DSP: `double` there is native, while on pi32v2 it is
soft-float and costs far more. The float32 number is the one that transfers,
because pi32v2 has a single-precision FPU.

## Decision

**float32 DF2T for the audio path; double only for design and verification.**

Reasons, from the table:

* float32 gain error is ≤ 0.004 dB across the band — a factor of 25 below the
  audibility threshold, and 20× better than int32 DF1 at 50 Hz.
* float32 residual is ~95 dB at 1 kHz and 12 kHz, i.e. ~0.0018 % — about 40 dB
  below the distortion of a 40 mm driver at normal levels.
* float32 runs at native FPU speed; double does not.

DF2T int64 stays in the tree as the fallback for builds without an FPU and is
the better choice below ~100 Hz (74 dB vs 59 dB), which is why the low-bass band
can be pinned to it if a future measurement shows it matters.

## The correction loop (the "AI precision" part, concretely)

The remaining systematic error is not noise, it is the difference between the
*designed* response and the *realized* response after quantization. That is a
fitting problem, not a precision problem, so it can be driven to zero:

1. Build the target response `T(f)` (Harman, a measured curve from REW, or a
   per-unit measurement).
2. Design the cascade by least squares: minimize `Σ |20log10|H(f)| − T(f)|²`
   over band gains (and optionally f, Q) with a stability constraint.
3. Quantize to the target numeric format, then **recompute the realized
   response from the quantized coefficients** — exactly what
   `ok_peq_response_db` does.
4. If the realized response deviates, nudge the design and repeat. Two or three
   iterations drive the deviation below 0.001 dB because the map from
   coefficient to response is smooth and monotone near the optimum.
5. Verify in `oksim`: gain error and residual per probe frequency, on the real
   DSP code, against the double model.

This is the same shape as calibrating a model against ground truth: a forward
model (coefficients → response), a measured residual, and a correction step.
It removes the systematic part completely, which is the only part that is
mathematically removable. Noise stays, and it sits 40 dB under the driver.

## What is not claimed

* The numbers above are host measurements, not on-target. The DSP will differ;
  the methodology transfers, and the same `oksim` table is the gate.
* float32 is not "infinite precision". It is precision that is provably below
  the transducer's own noise floor, which is the definition of enough.
* No claim that any of this is audible against double. It is not. The point is
  to know that, by measurement, instead of assuming it.
