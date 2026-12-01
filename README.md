# OpenKuma

Open firmware, tooling and audio stack for the **Onikuma / Onikuma B2** Bluetooth
headset (JieLi **JL7018M8 / AC701N**, 1 MiB NOR, pi32v2 @ 160 MHz).

Stock firmware ships a fixed tuning, no companion app link, and no way to update
without the vendor's Windows-only flasher. OpenKuma replaces the application
layer while keeping the factory boot layer untouched, so a bad build can be
recovered instead of bricking the device.

> **Status: not yet booted on hardware.** The image builds, passes structural
> verification and 48k host assertions, but the one pair available for testing
> is currently unreachable over USB. Nothing here claims otherwise.

## Why

- The vendor flasher is Windows-only and closed. `b2tool` is a single C
  executable that speaks the loader protocol over USB directly.
- The flash image format is undocumented. It was recovered from a device dump:
  SFC cipher, 32-byte directory entries with CRC16, a nested resource archive,
  and an ENC-scrambled boot layer.
- The stock tuning is a fixed 9-band curve with a -7 dB global gain. OpenKuma
  runs a measurable DSP chain instead: 10-band parametric EQ, preamp with
  automatic headroom, look-ahead limiter, crossfeed, loudness, balance, mono.

## Architecture

```
boot layer (0x0..0x1000)        factory, byte-identical, never erased
  └─ app area (0x1000..)        our application + resources
       └─ VM / BTIF / key_mac   settings, BT config, identity
```

- **Fault containment.** Every optional module reports `probe()`. A module
  without its data returns `UNAVAILABLE` and the core keeps running — this is a
  direct response to hanging a device by enabling ANC without calibration data.
- **Safe mode.** Two failed boots and the supervisor keeps the core alive with
  optional modules disabled.
- **App-only updates.** `b2tool flashapp <image> <end>` rewrites only
  `0x1000..end`. The boot layer, user settings and BT identity are never
  touched, so a power cut mid-update still leaves a bootable device.

## Audio

The chain runs on decoded music inside the audio stream handler, which system
tones never enter — so prompts and call audio are untouched without a flag.

```
s16 -> float -> preamp -> 10-band PEQ -> loudness -> crossfeed -> limiter
    -> balance -> mono -> s16
```

Measured on the host against a double-precision reference:

| Format | Gain error @50 Hz | Residual |
|---|---:|---:|
| int32 DF1 | -0.0754 dB | 31.8 dB |
| float32 DF2T | +0.0036 dB | 59.5 dB |
| int64 DF2T | +0.0004 dB | 74.4 dB |

float32 is what ships: the gain error is two orders of magnitude below
audibility and the core has a single-precision FPU.

EQ fitting is a Gauss-Newton least-squares fit with Levenberg damping and an
outer quantisation-correction loop: 2.892 dB -> 0.409 dB max error, and the
realised response after quantisation improves from 0.0138 dB to 0.00156 dB.

## Verification

`b2verify` models what the loader does with an image and refuses to let a
release through if the structure is wrong. It passes the factory image 17/17,
which is what makes the model trustworthy.

```
tools/b2verify.py build/openkuma.bin dumps/stock.bin app.bin
```

The host suite covers the DSP maths, the RCSP protocol, the OTA state machine
and the supervisor: 48 170 assertions, 0 failures.

## Layout

```
src/            portable C: core, PEQ, DSP chain, presets, RCSP, OTA, hook
tools/          b2tool (USB flasher), b2pack, b2verify, inspect, blake3
firmware/       board overlay and patches applied to a vendor SDK you supply
docs/           architecture, audio, firmware format, OTA
site/           project site (GitHub Pages)
```

## Building

You need the JieLi pi32v2 toolchain and the AC701N vendor SDK, neither of which
are redistributed here for licensing reasons. Place them under `toolchain/` and
`firmware/vendor/`, then:

```
./build.sh                 # build the SDK with our overlay
python3 tools/b2pack.py --stock dumps/stock.bin --app ... --out build/openkuma.bin
python3 tools/b2verify.py build/openkuma.bin dumps/stock.bin app.bin
```

Bring your own dump: `b2tool dump stock.bin` with the device in UBOOT mode.

## Licence

Our code is MIT. The vendor SDK, the factory firmware dump and the tools built
from them are **not** distributed here. "Onikuma", "Onikuma" and "JieLi" belong
to their owners; this project is not affiliated with either.
