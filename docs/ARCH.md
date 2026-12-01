# OpenKuma firmware architecture

## Why the last flash bricked

I enabled `CONFIG_ANC_ENABLE=1` while the ANC calibration files
(`anc_coeff.bin`, `anc_gains.bin`) did not exist. ANC init ran inside the boot
path, before USB/BT came up, and never returned. Result: no USB, no audio, no
key handling — the device looked dead while the silicon was fine.

The fix is not "be more careful". It is a boot structure in which **no optional
feature can run before the core is alive**, plus a recovery path that survives
a bad app. That is what this document specifies, and `src/oksim` proves on the
host.

## Layers

```
  boot ROM            fixed in silicon; entry to UBOOT on USB_KEY / bad flash
   └ uboot.boot       vendor second stage, never written by us
      └ core          clock, PMU, DAC/ADC, BT stack, key scan, USB, watchdog
         ├ module     PEQ/DRC, RCSP, voice, gestures, ANC, OTA
         └ shell      protocol surface the app talks to (RCSP frames)
```

The core is the only code allowed in the boot path. Modules are probed after the
core reports healthy, and initialised **one per main-loop pass**, so a slow or
hanging module costs one tick, not the boot.

There is no MMU and no process isolation on pi32v2. "Kernel" here means a
strict call order plus measured deadlines, not protected memory. Every claim
below is enforced by code in `src/` and asserted by `src/oksim`.

## The five mechanisms that make bricking hard

**1. Core-first boot.** `ok_core_bringup()` never calls a module. Modules are
probed only after `healthy=1`, and init runs deferred. A module cannot prevent
USB or audio from coming up.
*Test:* `supervisor containment` — a module with a 500 ms init against a 100 ms
budget ends `FAULTED`, core stays healthy, the next module still runs.

**2. Module budgets.** The supervisor reads a real millisecond clock around
each init and tick. Exceeding the budget twice disables the module
(`OK_ST_FAULTED`) and calls its `disable`. Shell faults never touch the core or
the boot counter.
*Test:* `supervisor tick overrun` — first overrun tolerated, second disables,
`boot_count` stays 0.

**3. Safe mode with a boot counter.** `struct ok_boot_info.boot_count` lives in
retained RAM across resets. If the app does not reach healthy, the counter
increments; at `OK_BOOT_SAFE_AFTER` (2) the next boot sets `safe_mode=1` and
`usb_forced=1`, skips every non-critical module, and keeps USB up so the device
is reflashable without opening it. A boot that stays healthy for
`OK_HEALTHY_HOLD_MS` (5 s) clears the counter.
*Test:* `supervisor safe mode`, `counter clears`.

**4. Missing prerequisites are not failures.** `probe()` answers
`OK_E_UNAVAILABLE` when a file, calibration blob or hardware variant is absent.
The module is skipped and reported, the core continues. ANC without
coefficients is now an unavailable module, not a hang.
*Test:* `supervisor containment` (`anc -> unavailable`).

**5. The boot layer is read-only for us.** `0x0..0x1000` (uboot.boot,
isd_config, key_mac) is copied verbatim from the stock dump on every image we
build, and OTA is only ever allowed to write the app/resource area. The ROM's
UBOOT therefore always remains reachable: a wrong app means a bad app, never a
dead bootloader. `tools/b2pack.py` re-asserts this on every pack, and the build
prints `boot layer identical: True`.

## What "unkillable" honestly means

We can guarantee: a bad app always lands in safe mode or UBOOT, because the
core path and the boot layer are protected.

We cannot guarantee: recovery from a physically damaged flash, or from firmware
that writes `0x0..0x1000`. So the OTA writer will refuse any image whose target
range intersects the boot layer, and refuses to erase before the new image has
passed CRC and BLAKE3 on the host side.

Single-bank flash (1 MiB, 730 KB app) leaves no room for a true A/B slot. That
is the one real limitation; it is why safe mode and USB recovery are mandatory
rather than optional.

## Size and speed

Measured on the host build (`size`, x86-64, `-O2`):

| Unit | text | data | bss |
|---|---:|---:|---:|
| `ok_core` (supervisor, safe mode) | 2 695 B | 0 | 0 |
| `ok_peq` (10 biquads + response) | 2 349 B | 0 | 176 B |
| `ok_rcsp` (frame + dispatch) | 2 071 B | 0 | 0 |
| `oksim` (emulator, not flashed) | 15 814 B | 728 B | 232 B |

The firmware adds ~7 KB of code and 176 B of RAM when the modules are linked in.
That is noise against a 730 KB app, which is the point: containment is cheap.

Speed rules, applied per function, not per file:
- `-Oz` + LTO + `--gc-sections` for everything cold (boot, UI, protocol).
- `-O2` only for the DSP hot path (biquads, DRC, ANC), measured on target.
- No dynamic allocation anywhere in the core; all state is static.
- Biquads in direct form I with one state pair per band: 10 bands, 96 kHz
  capable at ~20 MFLOP/s, which is nothing for a 160 MHz DSP.

## Control surface

The app talks RCSP frames (`ok_rcsp`). One envelope, one dispatch table:

| Command | Meaning |
|---|---|
| `OK_CMD_PING` | liveness, returns a token |
| `OK_CMD_DEV_INFO` | model, firmware version, BLAKE3 of the running image |
| `OK_CMD_EQ_SET_BAND` | band index, freq, gain, Q |
| `OK_CMD_EQ_PRESET` | flat / harman / game, or a stored per-unit profile |
| `OK_CMD_EQ_GET_CURVE` | computed magnitude response for the UI to draw |
| `OK_CMD_ANC_MODE` | off / transparency / anc, answers `unavailable` if no calibration |
| `OK_CMD_VOICE_PACK` | list/select/upload voice resources |
| `OK_CMD_GESTURE_MAP` | bind key events to actions |
| `OK_CMD_OTA_*` | begin / chunk / commit, refuses boot-layer targets |

Unknown command → `OK_E_NOTSUP`. Bad CRC → `OK_E_INVAL`. Neither reaches the
core, and neither can fault the transport.

## Forkability

```
bulba-b2/
  src/                 kernel + shell logic, host-testable, no vendor types
  src/oksim            emulator: 48 073 assertions, 0 failures
  firmware/overlay/    the ONLY vendor files we change, by SDK-relative path
  firmware/apply-overlay.sh
  tools/b2tool.c       dump / write / verify / reset over USB (no deps)
  tools/b2pack.py      image builder with boot-layer protection
  tools/blake3.py      hashes, verified against the official vectors
  build.sh             SDK -> app.bin -> image -> manifest
  docs/                this file, FIRMWARE.md
```

The vendor SDK is never committed. `apply-overlay.sh` copies our five files onto
a fresh SDK, printing `patched`/`same` per file, so a fork is: fetch SDK, apply
overlay, build. No binary blobs in the tree, no hidden edits.

Reproducibility: `build.sh` prints sizes, per-entry CRCs, and the BLAKE3 of the
image. Two builds of the same tree produce the same hash.

## Roadmap with gates

1. **Recover**: UBOOT + `stock-restore.bin` (armed watcher). Gate: device
   enumerates and plays a prompt.
2. **Minimal core**: PEQ + RCSP only, USB on, no ANC/gestures/voice. Gate:
   boots, enumerates, survives 3 power cycles, boot counter stays 0.
3. **Modules one by one**, each behind `probe()`: voice, gestures, then ANC
   with real calibration. Gate: after each, 3 power cycles + safe-mode drill
   (inject a failing module in a test build, confirm safe mode engages).
4. **OTA**: refuses boot-layer writes, verifies CRC+BLAKE3, single-bank
   warning surfaced in the app. Gate: interrupted-OTA drill on the bench pair.

## Integration into the firmware (0.4.0)

Out of the tree and into the build:

* `firmware/overlay/apps/openkuma/` holds the layer; patch `0002` adds those
  files to `c_SRC_FILES` and `-Iapps/openkuma` to `INCLUDES`.
* `board_init()` calls `ok_app_init()` as its last statement. Everything the
  board does (clocks, DAC, BT) therefore happens before the supervisor exists.
* The supervisor ticks from a 10 ms user timer. With no module registered it
  does nothing but count, so linking it cannot change stock behaviour.
* `ok_app_modules.c` registers one module, `audio`. Its `probe()` returns
  `OK_E_UNAVAILABLE` unless `OK_AUDIO_PATH_ENABLE` is defined, i.e. the DSP is
  in the image but not in the audio path until the device has booted this
  firmware and been verified.

### Cost, measured on the linked image

| Build | app.bin | Δ vs 0.3.0 |
|---|---:|---:|
| 0.3.0 (no layer) | 713 728 B | — |
| + layer, double math | 733 432 B | +19 704 B |
| + layer, float transcendentals | **731 000 B** | **+17 272 B** |

The isolated-object estimate was 9.8 KB; the linked reality is 17.3 KB, because
the design code pulls `powf`/`sinf`/`cosf` out of libm. That gap is the lesson:
object sizes lie, linked sizes do not. Switching to single-precision
transcendentals recovered 2.4 KB and keeps the FPU configured at single
precision.

Free flash before `key_mac`: **36 107 B** (was 59 904 B).

### Test coverage of the integrated code

`make -C src test` now exercises the *shipped* handlers, not a copy:

* every command: happy path plus rejected length, rejected enum, clamped range;
* 200 000 fuzz frames with valid envelopes (so they reach the handlers) and
  random commands/payloads: 1 757 accepted, 198 243 rejected, no crash;
* 48 153 assertions, 0 failures.

## Boot verification gate (b2verify)

`tools/b2verify.py` models what the loader does with an image and refuses to
let a release through if the structure is wrong. It runs as a release gate:

| Check | Why it matters |
|---|---|
| image is exactly 1 MiB | short images leave stale bytes |
| boot layer byte-identical to stock | a wrong uboot is the only true brick |
| scrambler is the exact inverse | proves the cipher, not just the output |
| top dir crc-valid (ENC 0xFFFF) | the ROM walks this directory first |
| every chain entry crc-valid | a bad hcrc stops the walk |
| chain entries do not overlap | overlapping spans corrupt reads |
| app payload == app.bin | what we built is what ships |
| entry address 0x6000100 | wrong entry = no boot |
| app+resources end before VM | overflow silently overwrites settings |
| key_mac untouched | stock keeps it in the clear |

Control: the same verifier passes the **stock** image (17/17), so the model
matches a known-bootable image. Our 0.7.1 also passes 17/17.

### The bug it found

`b2pack.py` was scrambling `0x1000..0x100000`, which includes `key_mac` at
`0xFFF00`. The stock image leaves that region in the clear (its bytes are 0xFF,
and scrambling 0xFF cannot yield 0xFF). Every image before 0.7.1 therefore had
a scrambled `key_mac`: at best the device loses its BT identity, at worst the
loader rejects the tail. Fixed by scrambling only `0x1000..0xFFF00`, and the
verifier now asserts the region is untouched.

That is exactly the class of defect the user asked to catch in simulation
rather than on the device.

## 0.7.2: factory resources, our app, app-only updates

The image now ships the **factory** resources taken from the device dump
(tone 68 448 B instead of the SDK's 73 264 B, factory cfg_tool, factory
`p11_code.bin` **and** `p11_code_ex.bin`, factory `eq_cfg_hw`). The only
deliberate removal is `eq_cfg_h1/h2/h3` (three alternate EQ curves, 3 543 B),
which is what makes the image fit: our app is 1 660 B larger than stock and the
factory layout has almost no headroom.

Result: the image differs from a device that boots in exactly two ways — our
`app.bin`, and three unused alternate EQ curves. Everything else is byte for
byte the factory data.

### Updating without touching the kernel

`b2tool flashapp <image> <end_hex>` erases and writes only `0x1000..end`,
leaving the boot layer, VM (user settings), BTIF and `key_mac` untouched. For
0.7.2 `end` is `0xd73fc`.

Rationale: the boot layer is the only thing that can brick the device. If it is
never erased, a power cut in the middle of an update still leaves a bootable
ROM, and the user's settings survive the update. The OTA state machine enforces
the same rule (it rejects any write below `0x1000`).
