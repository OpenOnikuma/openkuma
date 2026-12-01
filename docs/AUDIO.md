# Audio chain: everything the app can change, and the guardrails

## Codec selection — the correction

I was wrong to say "the phone decides, not the headset". What actually happens:

* the headset **advertises** which codecs it can decode (SBC, AAC, LHDC, LDAC, …);
* the phone picks from that advertised set;
* on Android the user can force a codec in Developer options — **but only among
  what the headset advertised**.

So the headset's capability list is the gate, and the phone's choice is the
policy. In our firmware the gate is `TCFG_BT_SUPPORT_*`; enabling LHDC there
adds it to the advertised set and Android will then offer it.

## Chain, in order

```
input -> preamp -> PEQ (10 sections) -> loudness -> crossfeed -> limiter -> DAC
```

## Why "random distortion" happens, and the fix

A PEQ boost adds gain. If a user boosts +9 dB at 60 Hz and the preamp stays at
0 dB, a full-scale bass note exceeds 0 dBFS and clips — that crackle is the
"random distortion" in most EQ apps.

The fix is arithmetic, not taste: measure the realised response, then set the
preamp to cancel its peak.

```
peak = max over 20 Hz..20 kHz of |H(f)|          (ok_peq_peak_db)
preamp = -(peak + 0.5 dB)   when peak > 0        (ok_preamp_for_peak_db)
```

Verified: a preset with +9 dB at 60 Hz and +6 dB at 1 kHz has a realised peak
above 0 dB, and with the computed preamp a full-scale sine produces **zero**
samples over 1.0 (48 000 samples tested, 0 clips). The limiter then catches
anything the user does on top, with a hard ceiling at −0.1 dBFS.

## Features, per command

| Command | Range | Clamp | Notes |
|---|---|---|---|
| `EQ_SET_BAND` | 10 bands, 20 Hz–20 kHz | freq < fs/2, Q 0.1–20, gain ±24 dB | type: peak / low shelf / high shelf / HP / LP |
| `EQ_PRESET` | stock / delta_harman / delta_game / user | ≤ 24 dB per band | deltas stay ≤ 5 dB by design |
| `PREAMP` | auto or manual | ≤ 0 dB | auto is the default; manual only for measurement |
| `LIMITER` | threshold −20…0 dBFS, ceiling −6…0 dBFS | ceiling ≤ 0 | attack 0.1–50 ms, release 5–1000 ms |
| `CROSSFEED` | mix 0–100 %, cutoff 400–2000 Hz, delay 0–1 ms | — | Bauer-style, centred bass without smearing highs |
| `LOUDNESS` | low ≤ 12 dB, high ≤ 6 dB | — | compensation fades out as volume rises |
| `BALANCE` | −12…+12 dB per channel | — | channel trim |
| `MONO` | off/on | — | for calls / single-sided listening |
| `DRC` | on/off, preset | — | vendor DRC already runs; app toggles it |

Every parameter is validated and clamped on the headset side, so a buggy or
malicious app cannot ask for a setting that clips, oscillates or deafens. A
rejected value returns `OK_E_INVAL`; it never faults the audio path.

## Measured in the emulator (`make -C src test`, 48 108 assertions)

| Behaviour | Result |
|---|---|
| Preamp cancels a boosted preset's peak | peak + margin + preamp = 0.00 dB (0.01 dB) |
| Full-scale input with preamp | 0 / 48 000 samples clip |
| Limiter on 2× overload | ceiling never exceeded |
| Limiter does not mute | gain reduction active, signal passes |
| Crossfeed mix at 1 kHz | moderate level, opposite channel non-zero |
| Crossfeed at 10 kHz | at least 40 % below the 1 kHz level (low-pass) |
| Loudness at volume 0.5 | bass lifted relative to full volume |
| Loudness at volume 1.0 | signal untouched |

## What still cannot be fixed in software

Distortion of the driver itself, excursion limits in the deep bass, and the
absence of a per-unit measurement. EQ can shape what the driver is fed; it
cannot make it a different driver. See `docs/SOUND.md`.
