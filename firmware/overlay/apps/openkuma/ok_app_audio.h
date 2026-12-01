/* Audio chain entry points used by the firmware glue. */
#ifndef OK_APP_AUDIO_H
#define OK_APP_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Set up defaults: stock preset, auto preamp, limiter at -1 dBFS. */
void ok_audio_state_init(double sample_rate);

/* Run one block through: preamp -> PEQ -> loudness -> crossfeed -> limiter
 * -> balance -> mono. In place, interleaved by channel. Returns 0 on success,
 * negative if the chain is not ready (caller should pass audio through). */
int ok_audio_process_block(float *left, float *right, int frames);

/* Interleaved s16 stereo in place: converts, runs the chain, saturates back.
 * Used by the firmware hook; leaves the buffer untouched if the chain is not
 * ready, so a failed init cannot silence playback. */
void ok_dsp_hook_apply(short *data, int samples, unsigned sample_rate);

/* Introspection for tests and diagnostics. */
double ok_app_audio_preamp_db(void);
double ok_app_audio_loudness_low_db(void);

#ifdef __cplusplus
}
#endif

#endif
