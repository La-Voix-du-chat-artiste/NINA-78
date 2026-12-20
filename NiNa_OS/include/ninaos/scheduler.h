#ifndef NINAOS_SCHEDULER_H
#define NINAOS_SCHEDULER_H

#include "common.h"

#define NINAOS_MAX_TASKS 8
#define NINAOS_TASK_STACK_WORDS 32
#define NINAOS_NO_TASK ((size_t)-1)

typedef enum {
    NINAOS_TASK_READY = 0,
    NINAOS_TASK_RUNNING,
    NINAOS_TASK_SLEEPING,
    NINAOS_TASK_BLOCKED,
    NINAOS_TASK_TERMINATED
} NinaOsTaskState;

typedef struct NinaOsTask {
    uint32_t id;
    NinaOsTaskState state;
    uint64_t wake_tick;
    uint32_t run_count;
    bool used;
    uint64_t stack[NINAOS_TASK_STACK_WORDS];
    uintptr_t stack_pointer;
    size_t stack_used;
} NinaOsTask;

typedef struct NinaOsScheduler {
    NinaOsTask tasks[NINAOS_MAX_TASKS];
    size_t current;
    uint64_t tick;
    bool interrupt_masked;
    bool idle_active;
} NinaOsScheduler;

typedef struct NinaOsTaskSnapshot {
    uint32_t id;
    NinaOsTaskState state;
    uint32_t run_count;
    uint64_t wake_tick;
    /* Fixed-table slot is the round-robin position; current identifies the
     * most recently selected task, including one that has yielded. */
    uint32_t slot;
    bool current;
} NinaOsTaskSnapshot;

typedef void (*NinaOsTaskStep)(NinaOsTask *task, void *ctx);

/* Task-table mutation and step/yield/sleep/terminate require an unmasked
 * scheduler. scheduler_on_tick() requires the IRQ-masked section. The host
 * mask flag is a model; target ports must provide real atomic masking. */
NinaOsStatus scheduler_init(NinaOsScheduler *scheduler);
NinaOsStatus scheduler_add_task(NinaOsScheduler *scheduler, uint32_t id);
NinaOsStatus scheduler_remove_task(NinaOsScheduler *scheduler, uint32_t id);
NinaOsStatus scheduler_step(NinaOsScheduler *scheduler, NinaOsTaskStep step,
                            void *ctx);
NinaOsStatus scheduler_yield(NinaOsScheduler *scheduler);
NinaOsStatus scheduler_sleep_current(NinaOsScheduler *scheduler,
                                     uint64_t wake_tick);
NinaOsStatus scheduler_terminate_current(NinaOsScheduler *scheduler);
NinaOsStatus scheduler_irq_enter(NinaOsScheduler *scheduler);
NinaOsStatus scheduler_irq_exit(NinaOsScheduler *scheduler);
NinaOsStatus scheduler_on_tick(NinaOsScheduler *scheduler);
/* out == NULL with capacity == 0 queries the required count and returns
 * NINAOS_ERR_LIMIT when tasks are present. */
NinaOsStatus scheduler_snapshot(const NinaOsScheduler *scheduler,
                                NinaOsTaskSnapshot *out, size_t capacity,
                                size_t *count);
NinaOsTask *scheduler_current_task(NinaOsScheduler *scheduler);

#endif
