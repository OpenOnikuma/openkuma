#include "ok_core.h"

static void logf_(struct ok_core *c, const char *msg, const char *arg)
{
    if (!c->log) return;
    c->log(c->log_ctx, msg, arg ? arg : "");
}

static void module_probe_all(struct ok_core *c);

const char *ok_state_name(enum ok_module_state st)
{
    switch (st) {
    case OK_ST_PROBED: return "probed";
    case OK_ST_READY: return "ready";
    case OK_ST_RUNNING: return "running";
    case OK_ST_UNAVAILABLE: return "unavailable";
    case OK_ST_FAULTED: return "faulted";
    }
    return "?";
}

void ok_core_init(struct ok_core *c, struct ok_boot_info *boot,
                  ok_now_fn now, void *now_ctx,
                  ok_core_log_fn log, void *log_ctx)
{
    int i;
    c->nmods = 0;
    c->next_init = 0;
    c->healthy = 0;
    c->started_ms = 0;
    c->last_tick_ms = 0;
    c->boot = boot;
    c->now = now;
    c->now_ctx = now_ctx;
    c->log = log;
    c->log_ctx = log_ctx;

    for (i = 0; i < OK_MAX_MODULES; i++) c->mods[i] = 0;

    /* Boot policy: decide safe mode BEFORE any module runs. */
    if (boot->boot_count >= OK_BOOT_SAFE_AFTER) {
        boot->safe_mode = 1;
        boot->usb_forced = 1;
        logf_(c, "SAFE MODE: %s", "previous boots never reached healthy");
    }
}

enum ok_rc ok_core_register(struct ok_core *c, struct ok_module *m)
{
    if (c->nmods >= OK_MAX_MODULES) return OK_E_NOSPC;
    if (!m || !m->ops) return OK_E_INVAL;
    m->state = OK_ST_PROBED;
    m->overruns = 0;
    m->last_cost_ms = 0;
    if (!m->budget_ms) m->budget_ms = 50;
    c->mods[c->nmods++] = m;
    return OK_OK;
}

enum ok_rc ok_core_bringup(struct ok_core *c, int host_err)
{
    if (host_err) {
        /* Core hardware failed: this is the one case where a reset is the
         * correct answer, because nothing safe can run. */
        logf_(c, "core bringup FAILED (%s)", "host error");
        c->boot->boot_count++;
        return OK_E_FAULT;
    }
    c->healthy = 1;
    c->boot->healthy = 1;
    logf_(c, "core healthy (%s)", "");
    /* Only now, with audio/BT/USB already up, do modules get a say. */
    module_probe_all(c);
    return OK_OK;
}

static void module_fault(struct ok_core *c, struct ok_module *m, const char *why)
{
    if (m->state == OK_ST_FAULTED) return;
    m->state = OK_ST_FAULTED;
    if (m->ops->disable) m->ops->disable(m);
    if (c->log) c->log(c->log_ctx, "module %s -> FAULTED (%s)", m->name, why);
    if (m->critical) {
        logf_(c, "critical module fault, requesting reset (%s)", m->name);
        c->boot->boot_count++;
    }
}

static void module_probe_all(struct ok_core *c)
{
    int i;
    for (i = 0; i < c->nmods; i++) {
        struct ok_module *m = c->mods[i];
        if (c->boot->safe_mode && !m->critical) {
            m->state = OK_ST_UNAVAILABLE;
            if (c->log) c->log(c->log_ctx, "module %s skipped (safe mode)", m->name, "");
            continue;
        }
        enum ok_rc rc = m->ops->probe ? m->ops->probe(m) : OK_OK;
        if (rc == OK_OK) {
            m->state = OK_ST_READY;
        } else if (rc == OK_E_UNAVAILABLE) {
            m->state = OK_ST_UNAVAILABLE;
            if (c->log) c->log(c->log_ctx, "module %s unavailable, core continues", m->name, "");
        } else {
            module_fault(c, m, "probe failed");
        }
    }
}

void ok_core_tick(struct ok_core *c)
{
    int i;
    ok_ms_t now_ms = c->now ? c->now(c->now_ctx) : 0;

    if (!c->started_ms) c->started_ms = now_ms;
    c->boot->uptime_ms = now_ms - c->started_ms;

    if (!c->healthy) {
        c->last_tick_ms = now_ms;
        return;
    }

    /* One deferred init per tick keeps the audio path responsive: no module
     * can monopolise the main loop during bring-up. */
    if (c->next_init < c->nmods) {
        struct ok_module *m = c->mods[c->next_init++];
        if (m->state == OK_ST_READY) {
            ok_ms_t t0 = c->now ? c->now(c->now_ctx) : 0;
            enum ok_rc rc = m->ops->init ? m->ops->init(m) : OK_OK;
            ok_ms_t t1 = c->now ? c->now(c->now_ctx) : 0;
            ok_ms_t cost = t1 - t0;
            m->last_cost_ms = cost;
            if (rc == OK_OK) {
                m->state = OK_ST_RUNNING;
                if (c->log) c->log(c->log_ctx, "module %s running", m->name, "");
            } else if (rc == OK_E_UNAVAILABLE) {
                m->state = OK_ST_UNAVAILABLE;
                if (c->log) c->log(c->log_ctx, "module %s unavailable", m->name, "");
            } else {
                module_fault(c, m, "init failed");
            }
            /* Budget is enforced on the measured cost, not trusted. */
            if (m->state == OK_ST_RUNNING && cost > m->budget_ms)
                module_fault(c, m, "init overran budget");
        }
    }

    for (i = 0; i < c->nmods; i++) {
        struct ok_module *m = c->mods[i];
        if (m->state != OK_ST_RUNNING) continue;
        ok_ms_t t0 = c->now ? c->now(c->now_ctx) : 0;
        m->ops->tick(m);
        ok_ms_t t1 = c->now ? c->now(c->now_ctx) : 0;
        ok_ms_t cost = t1 - t0;   /* a spinning module really does burn time */
        m->last_cost_ms = cost;
        if (cost > m->budget_ms) {
            if (++m->overruns >= 2)
                module_fault(c, m, "tick overran budget twice");
        } else {
            m->overruns = 0;
        }
    }

    /* Healthy long enough: the image proved itself, clear the counter. */
    if (c->boot->uptime_ms >= OK_HEALTHY_HOLD_MS && c->boot->boot_count) {
        c->boot->boot_count = 0;
        if (c->log) c->log(c->log_ctx, "boot counter cleared after %s", "healthy hold");
    }

    c->last_tick_ms = now_ms;
}

void ok_module_tick_done(struct ok_module *m, ok_ms_t cost_ms)
{
    m->last_cost_ms = cost_ms;
}

int ok_core_module_count(struct ok_core *c) { return c->nmods; }

struct ok_module *ok_core_module(struct ok_core *c, int idx)
{
    return (idx >= 0 && idx < c->nmods) ? c->mods[idx] : 0;
}

int ok_core_any_faulted(struct ok_core *c)
{
    int i;
    for (i = 0; i < c->nmods; i++)
        if (c->mods[i]->state == OK_ST_FAULTED) return 1;
    return 0;
}
