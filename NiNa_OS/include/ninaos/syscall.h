#ifndef NINAOS_SYSCALL_H
#define NINAOS_SYSCALL_H

#include "common.h"

#define NINAOS_PMP_MAX_REGIONS 8u
#define NINAOS_SYSCALL_MAX_CALLS 16u
#define NINAOS_SYSCALL_MAX_BUFFER 256u

#define NINAOS_PMP_READ  0x1u
#define NINAOS_PMP_WRITE 0x2u
#define NINAOS_PMP_EXEC  0x4u
#define NINAOS_PMP_PERM_MASK 0x7u

typedef enum {
    NINAOS_RING_KERNEL = 0,
    NINAOS_RING_USER = 1
} NinaOsRing;

typedef enum {
    NINAOS_CAP_UART_WRITE = 0x1u,
    NINAOS_CAP_DISPLAY_WRITE = 0x2u,
    NINAOS_CAP_PEEK = 0x4u,
    NINAOS_CAP_POKE = 0x8u,
    NINAOS_CAP_REBOOT = 0x10u
} NinaOsCapability;

typedef struct NinaOsPmpRegion {
    uint32_t base;
    uint32_t length;
    uint32_t permissions;
} NinaOsPmpRegion;

typedef struct NinaOsSyscallRequest {
    uint32_t call;
    uint32_t args[4];
    uint32_t buffer_offset;
    uint32_t buffer_length;
    uint32_t object_id;
    bool object_valid;
} NinaOsSyscallRequest;

typedef NinaOsStatus (*NinaOsSyscallHandler)(void *ctx,
                                              const NinaOsSyscallRequest *request);

typedef struct NinaOsSyscallEntry {
    uint32_t call;
    uint32_t required_capability;
    NinaOsSyscallHandler handler;
} NinaOsSyscallEntry;

/* Host model of the target region policy. hardware_supported=false always
 * returns UNSUPPORTED; it never emulates a successful hardware PMP setup. */
NinaOsStatus pmp_configure(const NinaOsPmpRegion *regions, size_t count,
                           size_t kernel_index, bool hardware_supported);

NinaOsStatus syscall_dispatch(const NinaOsSyscallEntry *table, size_t count,
                              const NinaOsSyscallRequest *request,
                              NinaOsRing ring, uint32_t capabilities,
                              void *ctx);

#endif
