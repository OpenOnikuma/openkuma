/* OpenKuma supervisor: the "kernel" side of the split.
 *
 * Invariants (these are what keep a buggy shell from turning the headset
 * into a brick):
 *   1. Core init never calls a module. Modules are probed after the audio/BT/
 *      USB path is already up, and initialised one per tick afterwards.
 *   2. A module that misses its budget is disabled. The core keeps running.
 *   3. If the core never reaches HEALTHY, a boot counter increments. At
 *      OK_BOOT_SAFE_AFTER the next boot skips every non-critical module and
 *      forces USB on, so the device stays reachable for reflashing.
 *   4. Modules can only fault themselves. Only a critical module fault or a
 *      core-side hardware check can request a reset.
 */
#ifndef OK_CORE_H
#define OK_CORE_H

#include "ok_types.h"

#define OK_MAX_MODULES 8
#define OK_BOOT_SAFE_AFTER 2      /* failed boots before safe mode */
#define OK_HEALTHY_HOLD_MS 5000   /* uptime needed to clear the counter */

struct ok_boot_info {
    uint32_t boot_count;      /* boots that never reached HEALTHY */
    int safe_mode;            /* 1 = core only, USB forced on */
    ok_ms_t uptime_ms;
    int healthy;              /* reached HEALTHY this boot */
    int usb_forced;           /* USB kept on by safe mode */
};

typedef void (*ok_core_log_fn)(void *ctx, const char *fmt, ...);
/* Monotonic millisecond clock. In firmware this is the hardware timer; the
 * supervisor reads it before and after each module call, so a module that
 * spins is measured, not trusted. */
typedef ok_ms_t (*ok_now_fn)(void *ctx);

struct ok_core {
    struct ok_module *mods[OK_MAX_MODULES];
    int nmods;
    int next_init;
    int healthy;
    ok_ms_t started_ms;
    ok_ms_t last_tick_ms;
    struct ok_boot_info *boot;
    ok_now_fn now;
    void *now_ctx;
    ok_core_log_fn log;
    void *log_ctx;
};

void ok_core_init(struct ok_core *c, struct ok_boot_info *boot,
                  ok_now_fn now, void *now_ctx,
                  ok_core_log_fn log, void *log_ctx);

/* Register a module. Returns 0 or OK_E_NOSPC. Registration order is the
 * init order. */
enum ok_rc ok_core_register(struct ok_core *c, struct ok_module *m);

/* Core-side hardware bring-up (clock, DAC/ADC, BT stack, keys, USB).
 * Must NOT touch modules. host_err != 0 means the core itself failed. */
enum ok_rc ok_core_bringup(struct ok_core *c, int host_err);

/* Advance the supervisor by one main-loop pass. Reads the clock itself, so
 * module cost is real elapsed time. */
void ok_core_tick(struct ok_core *c);
/* Module deadline helper: modules call this at tick entry to report cost. */
void ok_module_tick_done(struct ok_module *m, ok_ms_t cost_ms);

/* Introspection for the shell/CLI. */
int ok_core_module_count(struct ok_core *c);
struct ok_module *ok_core_module(struct ok_core *c, int idx);
const char *ok_state_name(enum ok_module_state st);
int ok_core_any_faulted(struct ok_core *c);

#endif
