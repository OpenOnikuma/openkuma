/* Vendor link gaps exposed by enabling RCSP in the headset configuration.
 *
 * These symbols belong to subsystems this board does not build (the local
 * music player is off: TCFG_APP_MUSIC_EN=0; the soundcard path exists only in
 * the central role). Enabling RCSP made two call sites reachable that the
 * vendor never linked in this configuration.
 *
 * The stubs are not silent: each call increments a counter that DEV_INFO
 * reports, so a wrong assumption shows up in diagnostics instead of hiding.
 */
#include <stdint.h>

uint32_t ok_vendor_stub_hits;

/* Music is not built into this firmware; the dev-online notification has no
 * consumer. Counted, not ignored. */
void music_task_dev_online_start(void)
{
    ok_vendor_stub_hits++;
}

/* Soundcard (UAC speaker path) is disabled in the peripheral role. */
void soundcard_close(void)
{
    ok_vendor_stub_hits++;
}
