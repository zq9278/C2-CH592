#ifndef C2_SCHEDULER_H
#define C2_SCHEDULER_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define C2_SCHED_MAX_TASKS  10u

typedef void (*c2_task_fn)(uint32_t now_us);

typedef struct {
    const char *name;
    c2_task_fn  fn;
    uint32_t    period_us;
    uint32_t    last_run_us;
    uint32_t    max_exec_us;
    bool        enabled;
} c2_task_t;

typedef struct {
    c2_task_t tasks[C2_SCHED_MAX_TASKS];
    uint8_t   count;
} c2_scheduler_t;

void c2_sched_init(c2_scheduler_t *s);
int  c2_sched_add(c2_scheduler_t *s, const char *name, c2_task_fn fn, uint32_t period_us);
void c2_sched_run(c2_scheduler_t *s, uint32_t now_us);

#ifdef __cplusplus
}
#endif

#endif /* C2_SCHEDULER_H */
