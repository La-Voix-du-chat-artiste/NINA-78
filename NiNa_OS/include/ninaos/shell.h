#ifndef NINAOS_SHELL_H
#define NINAOS_SHELL_H

#include "platform.h"
#include "scheduler.h"

#define NINAOS_SHELL_MEMORY_SIZE 256u
#define NINAOS_SHELL_LINE_SIZE 128u

typedef struct NinaOsShell {
    NinaOsScheduler *scheduler;
    const NinaOsHal *hal;
    bool privileged;
    uint8_t memory[NINAOS_SHELL_MEMORY_SIZE];
    char line[NINAOS_SHELL_LINE_SIZE];
    size_t line_length;
    bool line_overflow;
} NinaOsShell;

/* `ps` emits "ps <count>\\n" followed by one line per snapshot:
 * "<id> <state> <run_count> <wake_tick> <slot> <current>\\n".
 * State is ready/running/sleeping/blocked/terminated; slot is the fixed-table
 * round-robin position and current is 0 or 1. */
NinaOsStatus shell_init(NinaOsShell *shell, NinaOsScheduler *scheduler,
                        const NinaOsHal *hal, bool privileged);
NinaOsStatus shell_execute(NinaOsShell *shell, const char *line, size_t length);
NinaOsStatus shell_feed_byte(NinaOsShell *shell, uint8_t byte);

#endif
