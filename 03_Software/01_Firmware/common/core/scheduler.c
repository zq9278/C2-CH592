#include "core/scheduler.h"
#include "ch592_core.h"
#include <string.h>

void c2_sched_init(c2_scheduler_t *s) {
    memset(s, 0, sizeof(*s));
}

int c2_sched_add(c2_scheduler_t *s, const char *name, c2_task_fn fn, uint32_t period_us) {
    if (s->count >= C2_SCHED_MAX_TASKS || !fn || period_us == 0u) return -1;
    c2_task_t *t = &s->tasks[s->count];
    t->name        = name;
    t->fn          = fn;
    t->period_us   = period_us;
    t->last_run_us = c2_micros();
    t->max_exec_us = 0;
    t->enabled     = true;
    return (int)(s->count++);
}

void c2_sched_run(c2_scheduler_t *s, uint32_t now_us) {
    for (uint8_t i = 0; i < s->count; i++) {
        c2_task_t *t = &s->tasks[i];
        if (!t->enabled) continue;
        uint32_t elapsed = now_us - t->last_run_us;
        if (elapsed >= t->period_us) {
            /* Keep the 5 ms RF phase through normal jitter. After a long stall
             * skip missed slots, never burst commands back-to-back. */
            uint32_t late = elapsed - t->period_us;
            t->last_run_us = late < t->period_us / 2u ? now_us - late : now_us;
            uint32_t t0 = c2_micros();
            t->fn(now_us);
            uint32_t dt = c2_micros() - t0;
            if (dt > t->max_exec_us) t->max_exec_us = dt;
        }
    }
}
