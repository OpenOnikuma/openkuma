/* Module registration for the headset.
 *
 * Everything optional is registered here, and each module's probe() answers
 * whether the prerequisite exists. That is what keeps a missing calibration
 * file from ever reaching the boot path: the module simply reports
 * UNAVAILABLE and the core keeps running.
 *
 * The audio path module is deliberately registered with `critical = 0` and its
 * probe() currently reports UNAVAILABLE unless OK_AUDIO_PATH_ENABLE is defined
 * at build time. Enabling it is a one-line change once the device has booted
 * this firmware and been verified on the bench.
 */
#include "ok_core.h"
#include "ok_types.h"

#ifdef OK_AUDIO_PATH_ENABLE
#include "ok_peq.h"
#include "ok_dsp.h"
#include "ok_app_audio.h"
#endif

static enum ok_rc probe_audio(struct ok_module *m);
static enum ok_rc init_audio(struct ok_module *m);
static void tick_audio(struct ok_module *m);

static struct ok_module g_audio_mod = {
    .name = "audio",
    .ops = 0,
    .priv = 0,
    .state = OK_ST_PROBED,
    .budget_ms = 20,
    .critical = 0,
};

static const struct ok_module_ops g_audio_ops = {
    .probe = probe_audio,
    .init = init_audio,
    .tick = tick_audio,
    .disable = 0,
};

static enum ok_rc probe_audio(struct ok_module *m)
{
    (void)m;
#ifdef OK_AUDIO_PATH_ENABLE
    return OK_OK;
#else
    /* Not enabled in this build. Reported, not fatal. */
    return OK_E_UNAVAILABLE;
#endif
}

static enum ok_rc init_audio(struct ok_module *m)
{
    (void)m;
#ifdef OK_AUDIO_PATH_ENABLE
    ok_audio_state_init(48000.0);
    return OK_OK;
#else
    return OK_E_UNAVAILABLE;
#endif
}

static void tick_audio(struct ok_module *m)
{
    (void)m;
#ifdef OK_AUDIO_PATH_ENABLE
    ok_audio_tick();
#endif
}

void ok_app_modules_register(struct ok_core *c, struct ok_boot_info *b)
{
    (void)b;
    g_audio_mod.ops = &g_audio_ops;
    ok_core_register(c, &g_audio_mod);
}
