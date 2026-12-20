#include "ninaos/syscall.h"

NinaOsStatus pmp_configure(const NinaOsPmpRegion *regions, size_t count,
                           size_t kernel_index, bool hardware_supported)
{
    size_t i;
    size_t j;
    if (!hardware_supported) {
        /* The public contract is fail-closed and explicit about unsupported
         * hardware, even when the supplied policy is also malformed. */
        return NINAOS_ERR_UNSUPPORTED;
    }
    if (regions == NULL || count == 0 || count > NINAOS_PMP_MAX_REGIONS ||
        kernel_index >= count) {
        return NINAOS_ERR_INVALID;
    }
    for (i = 0; i < count; i++) {
        uint64_t end;
        if (regions[i].length == 0 ||
            (regions[i].permissions & ~NINAOS_PMP_PERM_MASK) != 0) {
            return NINAOS_ERR_INVALID;
        }
        end = (uint64_t)regions[i].base + (uint64_t)regions[i].length;
        if (end > (uint64_t)UINT32_MAX + 1u) {
            return NINAOS_ERR_OVERFLOW;
        }
        for (j = i + 1; j < count; j++) {
            uint64_t other_end = (uint64_t)regions[j].base +
                                 (uint64_t)regions[j].length;
            if ((uint64_t)regions[i].base < other_end &&
                (uint64_t)regions[j].base < end) {
                return NINAOS_ERR_INVALID;
            }
        }
    }
    if ((regions[kernel_index].permissions & NINAOS_PMP_READ) == 0 ||
        (regions[kernel_index].permissions & NINAOS_PMP_WRITE) != 0) {
        return NINAOS_ERR_PERMISSION;
    }
    return NINAOS_OK;
}

NinaOsStatus syscall_dispatch(const NinaOsSyscallEntry *table, size_t count,
                              const NinaOsSyscallRequest *request,
                              NinaOsRing ring, uint32_t capabilities,
                              void *ctx)
{
    size_t i;
    const NinaOsSyscallEntry *selected = NULL;
    uint32_t end;

    if (table == NULL || request == NULL || count == 0 ||
        count > NINAOS_SYSCALL_MAX_CALLS ||
        (ring != NINAOS_RING_KERNEL && ring != NINAOS_RING_USER)) {
        return NINAOS_ERR_INVALID;
    }
    for (i = 0; i < count; i++) {
        size_t j;
        if (table[i].call == 0 || table[i].handler == NULL ||
            (table[i].required_capability & ~0x1fu) != 0) {
            return NINAOS_ERR_INVALID;
        }
        for (j = 0; j < i; j++) {
            if (table[j].call == table[i].call) {
                return NINAOS_ERR_INVALID;
            }
        }
    }
    if (!request->object_valid) {
        return NINAOS_ERR_STATE;
    }
    if (request->buffer_offset > NINAOS_SYSCALL_MAX_BUFFER ||
        request->buffer_length > NINAOS_SYSCALL_MAX_BUFFER -
                                 request->buffer_offset) {
        return NINAOS_ERR_INVALID;
    }
    if (!ninaos_add_u32(request->buffer_offset, request->buffer_length, &end) ||
        end > NINAOS_SYSCALL_MAX_BUFFER) {
        return NINAOS_ERR_OVERFLOW;
    }
    for (i = 0; i < count; i++) {
        if (table[i].call == request->call) {
            selected = &table[i];
            break;
        }
    }
    if (selected == NULL) {
        return NINAOS_ERR_PERMISSION;
    }
    if (ring == NINAOS_RING_USER &&
        (capabilities & selected->required_capability) !=
            selected->required_capability) {
        return NINAOS_ERR_PERMISSION;
    }
    return selected->handler(ctx, request);
}
