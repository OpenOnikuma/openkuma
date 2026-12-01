/* OpenKuma core types. No libc dependency beyond stdint/stddef, so the same
 * code compiles for pi32v2 (firmware) and x86-64 (host emulator). */
#ifndef OK_TYPES_H
#define OK_TYPES_H

#include <stdint.h>
#include <stddef.h>

typedef uint32_t ok_ms_t;

/* Module lifecycle result. Negative values are faults, never asserts. */
enum ok_rc {
    OK_OK = 0,
    OK_E_UNAVAILABLE = -1,  /* prerequisite missing (file, calibration, hw) */
    OK_E_FAULT = -2,        /* module misbehaved; disable it, keep the core */
    OK_E_BUSY = -3,
    OK_E_INVAL = -4,
    OK_E_NOSPC = -5,
    OK_E_NOTSUP = -6,
};

enum ok_module_state {
    OK_ST_PROBED = 0,
    OK_ST_READY,
    OK_ST_RUNNING,
    OK_ST_UNAVAILABLE,
    OK_ST_FAULTED,
};

struct ok_module;

struct ok_module_ops {
    /* Called once, early, must be cheap and side-effect free: answers
     * "can this module work on this device at all?". */
    enum ok_rc (*probe)(struct ok_module *m);
    /* Deferred init. Runs after the core is healthy. May be slow but is
     * supervised: exceeding the budget faults the module, not the core. */
    enum ok_rc (*init)(struct ok_module *m);
    /* Periodic work. Must be bounded; the supervisor measures it. */
    void (*tick)(struct ok_module *m);
    /* Optional teardown when a module is disabled. */
    void (*disable)(struct ok_module *m);
};

struct ok_module {
    const char *name;
    const struct ok_module_ops *ops;
    void *priv;
    enum ok_module_state state;
    ok_ms_t budget_ms;      /* per-init / per-tick budget */
    ok_ms_t last_cost_ms;
    uint8_t overruns;       /* consecutive tick overruns */
    uint8_t critical;       /* 1 = core-owned, faults escalate to reset */
};

#endif
