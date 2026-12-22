#include "core/scheduler.h"
#include "ch592_core.h"
#include <string.h>

void c2_sched_init(c2_scheduler_t *s) {
    memset(s, 0, sizeof(*s));
}

int c2_sched_add(c2_scheduler_t *s, const char *name, c2_task_fn fn, uint32_t period_us) {
    if (s->count >= C2_SCHED_MAX_TASKS || !fn) return -1;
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
        if ((uint32_t)(now_us - t->last_run_us) >= t->period_us) {
            t->last_run_us = now_us;
            uint32_t t0 = c2_micros();
            t->fn(now_us);
            uint32_t dt = c2_micros() - t0;
            if (dt > t->max_exec_us) t->max_exec_us = dt;
        }
    }
}
