#ifndef NINAOS_TIME_H
#define NINAOS_TIME_H

#include "scheduler.h"

/* The scheduler tick is the monotonic hardware-tick model. The target timer
 * ISR must bracket scheduler_on_tick() with scheduler_irq_enter/exit().
 * The host model is single-threaded; a 32-bit target must also make 64-bit
 * tick/snapshot reads atomic with interrupt masking or a seqlock. */
/* sleep_ms() marks the current task sleeping and returns; the task step must
 * then return to scheduler_step(), which performs the next selection. Zero
 * duration is a no-op only in a valid, unmasked task context. */
NinaOsStatus time_uptime_ms(const NinaOsScheduler *scheduler,
                            uint32_t ticks_per_ms, uint64_t *out);
NinaOsStatus time_sleep_ms(NinaOsScheduler *scheduler, uint32_t ticks_per_ms,
                           uint64_t duration_ms);

#endif
