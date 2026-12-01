/* PCM hook: runs the OpenKuma chain on decoded music.
 *
 * Called from the audio stream handler with interleaved s16 stereo. The chain
 * works on deinterleaved float, so this converts in bounded blocks, processes,
 * and converts back with saturation. If the chain is not ready the buffer is
 * left untouched (pass-through), so a failed init can never silence the
 * device.
 */
#include "ok_types.h"
#include "ok_app_audio.h"

#define HOOK_FRAMES 96

static float hook_l[HOOK_FRAMES];
static float hook_r[HOOK_FRAMES];
static unsigned hook_sr;

static short sat16(float v)
{
    if (v > 32767.0f) return 32767;
    if (v < -32768.0f) return -32768;
    return (short)v;
}

void ok_dsp_hook_apply(short *data, int samples, unsigned sample_rate)
{
    int frames, done = 0, i;

    if (!data || samples < 4) return;
    if (sample_rate && sample_rate != hook_sr) {
        ok_audio_state_init((double)sample_rate);
        hook_sr = sample_rate;
    }
    frames = samples / 2;
    while (done < frames) {
        int n = frames - done;
        if (n > HOOK_FRAMES) n = HOOK_FRAMES;
        for (i = 0; i < n; i++) {
            hook_l[i] = data[(done + i) * 2] * (1.0f / 32768.0f);
            hook_r[i] = data[(done + i) * 2 + 1] * (1.0f / 32768.0f);
        }
        if (ok_audio_process_block(hook_l, hook_r, n) < 0) return;
        for (i = 0; i < n; i++) {
            data[(done + i) * 2] = sat16(hook_l[i] * 32767.0f);
            data[(done + i) * 2 + 1] = sat16(hook_r[i] * 32767.0f);
        }
        done += n;
    }
}
