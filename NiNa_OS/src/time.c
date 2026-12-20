#include "ninaos/time.h"

NinaOsStatus time_uptime_ms(const NinaOsScheduler *scheduler,
                            uint32_t ticks_per_ms, uint64_t *out)
{
    if (scheduler == NULL || out == NULL || ticks_per_ms == 0) {
        return NINAOS_ERR_INVALID;
    }
    *out = scheduler->tick / (uint64_t)ticks_per_ms;
    return NINAOS_OK;
}

NinaOsStatus time_sleep_ms(NinaOsScheduler *scheduler, uint32_t ticks_per_ms,
                           uint64_t duration_ms)
{
    uint64_t duration_ticks;
    uint64_t wake_tick;
    NinaOsTask *current;

    if (scheduler == NULL || ticks_per_ms == 0) {
        return NINAOS_ERR_INVALID;
    }
    current = scheduler_current_task(scheduler);
    if (current == NULL || scheduler->interrupt_masked ||
        (current->state != NINAOS_TASK_RUNNING &&
         current->state != NINAOS_TASK_READY)) {
        return NINAOS_ERR_STATE;
    }
    /* A zero-duration sleep is a no-op only in a valid task context.  It must
     * not silently succeed from an ISR or when no task is current. */
    if (duration_ms == 0) {
        return NINAOS_OK;
    }
    if (duration_ms > UINT64_MAX / (uint64_t)ticks_per_ms) {
        return NINAOS_ERR_OVERFLOW;
    }
    duration_ticks = duration_ms * (uint64_t)ticks_per_ms;
    if (scheduler->tick > UINT64_MAX - duration_ticks) {
        return NINAOS_ERR_OVERFLOW;
    }
    wake_tick = scheduler->tick + duration_ticks;
    /* Entering the sleeping state is the cooperative yield point. The next
     * scheduler_step() skips this task until scheduler_on_tick() wakes it. */
    return scheduler_sleep_current(scheduler, wake_tick);
}
