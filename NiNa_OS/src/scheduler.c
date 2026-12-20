#include "ninaos/scheduler.h"

static bool scheduler_valid(const NinaOsScheduler *scheduler)
{
    return scheduler != NULL &&
           (scheduler->current == NINAOS_NO_TASK ||
            scheduler->current < NINAOS_MAX_TASKS);
}

static size_t find_task(const NinaOsScheduler *scheduler, uint32_t id)
{
    size_t i;
    for (i = 0; i < NINAOS_MAX_TASKS; i++) {
        if (scheduler->tasks[i].used && scheduler->tasks[i].id == id) {
            return i;
        }
    }
    return NINAOS_NO_TASK;
}

NinaOsStatus scheduler_init(NinaOsScheduler *scheduler)
{
    if (scheduler == NULL) {
        return NINAOS_ERR_INVALID;
    }
    *scheduler = (NinaOsScheduler){0};
    scheduler->current = NINAOS_NO_TASK;
    return NINAOS_OK;
}

NinaOsStatus scheduler_add_task(NinaOsScheduler *scheduler, uint32_t id)
{
    size_t i;
    size_t free_slot = NINAOS_NO_TASK;
    uintptr_t stack_pointer;

    if (!scheduler_valid(scheduler)) {
        return NINAOS_ERR_INVALID;
    }
    if (scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    if (find_task(scheduler, id) != NINAOS_NO_TASK) {
        return NINAOS_ERR_INVALID;
    }
    for (i = 0; i < NINAOS_MAX_TASKS; i++) {
        if (!scheduler->tasks[i].used) {
            free_slot = i;
            break;
        }
    }
    if (free_slot == NINAOS_NO_TASK) {
        return NINAOS_ERR_LIMIT;
    }
    stack_pointer = (uintptr_t)&scheduler->tasks[free_slot].stack[
        NINAOS_TASK_STACK_WORDS];
    if (stack_pointer % _Alignof(uint64_t) != 0) {
        return NINAOS_ERR_STATE;
    }
    scheduler->tasks[free_slot] = (NinaOsTask){0};
    scheduler->tasks[free_slot].used = true;
    scheduler->tasks[free_slot].id = id;
    scheduler->tasks[free_slot].state = NINAOS_TASK_READY;
    scheduler->tasks[free_slot].stack_pointer = stack_pointer;
    return NINAOS_OK;
}

NinaOsStatus scheduler_remove_task(NinaOsScheduler *scheduler, uint32_t id)
{
    size_t index;
    if (!scheduler_valid(scheduler)) {
        return NINAOS_ERR_INVALID;
    }
    if (scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    index = find_task(scheduler, id);
    if (index == NINAOS_NO_TASK || index == scheduler->current) {
        return NINAOS_ERR_STATE;
    }
    scheduler->tasks[index] = (NinaOsTask){0};
    return NINAOS_OK;
}

NinaOsTask *scheduler_current_task(NinaOsScheduler *scheduler)
{
    if (!scheduler_valid(scheduler) || scheduler->current == NINAOS_NO_TASK ||
        scheduler->current >= NINAOS_MAX_TASKS ||
        !scheduler->tasks[scheduler->current].used) {
        return NULL;
    }
    return &scheduler->tasks[scheduler->current];
}

NinaOsStatus scheduler_step(NinaOsScheduler *scheduler, NinaOsTaskStep step,
                            void *ctx)
{
    size_t start = 0;
    size_t offset;
    size_t selected = NINAOS_NO_TASK;
    NinaOsTask *task;

    if (!scheduler_valid(scheduler) || step == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    if (scheduler->current != NINAOS_NO_TASK) {
        if (scheduler->current >= NINAOS_MAX_TASKS ||
            !scheduler->tasks[scheduler->current].used) {
            return NINAOS_ERR_STATE;
        }
        start = (scheduler->current + 1) % NINAOS_MAX_TASKS;
        if (scheduler->tasks[scheduler->current].state == NINAOS_TASK_RUNNING) {
            scheduler->tasks[scheduler->current].state = NINAOS_TASK_READY;
        }
    }
    for (offset = 0; offset < NINAOS_MAX_TASKS; offset++) {
        size_t index = (start + offset) % NINAOS_MAX_TASKS;
        if (scheduler->tasks[index].used &&
            scheduler->tasks[index].state == NINAOS_TASK_READY) {
            selected = index;
            break;
        }
    }
    if (selected == NINAOS_NO_TASK) {
        scheduler->current = NINAOS_NO_TASK;
        scheduler->idle_active = true;
        return NINAOS_OK;
    }
    scheduler->idle_active = false;
    scheduler->current = selected;
    task = &scheduler->tasks[selected];
    task->state = NINAOS_TASK_RUNNING;
    task->run_count++;
    step(task, ctx);
    if (task->state == NINAOS_TASK_RUNNING) {
        task->state = NINAOS_TASK_READY;
    }
    return NINAOS_OK;
}

NinaOsStatus scheduler_yield(NinaOsScheduler *scheduler)
{
    NinaOsTask *task = scheduler_current_task(scheduler);
    if (task == NULL || scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    if (task->state != NINAOS_TASK_RUNNING &&
        task->state != NINAOS_TASK_READY) {
        return NINAOS_ERR_STATE;
    }
    task->state = NINAOS_TASK_READY;
    return NINAOS_OK;
}

NinaOsStatus scheduler_sleep_current(NinaOsScheduler *scheduler,
                                     uint64_t wake_tick)
{
    NinaOsTask *task = scheduler_current_task(scheduler);
    if (task == NULL || scheduler->interrupt_masked ||
        wake_tick < scheduler->tick) {
        return NINAOS_ERR_STATE;
    }
    if (task->state != NINAOS_TASK_RUNNING &&
        task->state != NINAOS_TASK_READY) {
        return NINAOS_ERR_STATE;
    }
    task->state = NINAOS_TASK_SLEEPING;
    task->wake_tick = wake_tick;
    return NINAOS_OK;
}

NinaOsStatus scheduler_terminate_current(NinaOsScheduler *scheduler)
{
    NinaOsTask *task = scheduler_current_task(scheduler);
    if (task == NULL || scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    if (task->state != NINAOS_TASK_RUNNING &&
        task->state != NINAOS_TASK_READY) {
        return NINAOS_ERR_STATE;
    }
    task->state = NINAOS_TASK_TERMINATED;
    return NINAOS_OK;
}

NinaOsStatus scheduler_irq_enter(NinaOsScheduler *scheduler)
{
    if (!scheduler_valid(scheduler)) {
        return NINAOS_ERR_INVALID;
    }
    if (scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    scheduler->interrupt_masked = true;
    return NINAOS_OK;
}

NinaOsStatus scheduler_irq_exit(NinaOsScheduler *scheduler)
{
    if (!scheduler_valid(scheduler)) {
        return NINAOS_ERR_INVALID;
    }
    if (!scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    scheduler->interrupt_masked = false;
    return NINAOS_OK;
}

NinaOsStatus scheduler_on_tick(NinaOsScheduler *scheduler)
{
    size_t i;
    if (scheduler == NULL || !scheduler->interrupt_masked) {
        return NINAOS_ERR_STATE;
    }
    if (scheduler->tick == UINT64_MAX) {
        return NINAOS_ERR_OVERFLOW;
    }
    scheduler->tick++;
    for (i = 0; i < NINAOS_MAX_TASKS; i++) {
        NinaOsTask *task = &scheduler->tasks[i];
        if (task->used && task->state == NINAOS_TASK_SLEEPING &&
            task->wake_tick <= scheduler->tick) {
            task->state = NINAOS_TASK_READY;
            task->wake_tick = 0;
        }
    }
    return NINAOS_OK;
}

NinaOsStatus scheduler_snapshot(const NinaOsScheduler *scheduler,
                                NinaOsTaskSnapshot *out, size_t capacity,
                                size_t *count)
{
    size_t i;
    size_t required = 0;
    if (scheduler == NULL || count == NULL ||
        (out == NULL && capacity != 0)) {
        /* A NULL output with zero capacity is the required-capacity query. */
        return NINAOS_ERR_INVALID;
    }
    if (!scheduler_valid(scheduler)) {
        return NINAOS_ERR_STATE;
    }
    for (i = 0; i < NINAOS_MAX_TASKS; i++) {
        if (scheduler->tasks[i].used) {
            required++;
        }
    }
    *count = required;
    if (capacity < required) {
        return NINAOS_ERR_LIMIT;
    }
    required = 0;
    for (i = 0; i < NINAOS_MAX_TASKS; i++) {
        if (scheduler->tasks[i].used) {
            out[required].id = scheduler->tasks[i].id;
            out[required].state = scheduler->tasks[i].state;
            out[required].run_count = scheduler->tasks[i].run_count;
            out[required].wake_tick = scheduler->tasks[i].wake_tick;
            out[required].slot = (uint32_t)i;
            out[required].current = i == scheduler->current;
            required++;
        }
    }
    return NINAOS_OK;
}
