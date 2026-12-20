#ifndef NINAOS_VM_H
#define NINAOS_VM_H

#include "nbc.h"

#define NINAOS_VM_MAX_STACK 64u
#define NINAOS_VM_MAX_CALL_DEPTH 8u
#define NINAOS_VM_MAX_STEPS 10000u

typedef enum {
    NINAOS_VALUE_NIL = 0,
    NINAOS_VALUE_BOOL,
    NINAOS_VALUE_INT,
    NINAOS_VALUE_STRING
} NinaOsValueTag;

typedef struct NinaOsValue {
    NinaOsValueTag tag;
    union {
        bool boolean;
        int64_t integer;
        struct {
            const uint8_t *data;
            uint32_t length;
        } string;
    } as;
} NinaOsValue;

typedef NinaOsStatus (*NinaOsVmOutput)(void *ctx, const NinaOsValue *value);

typedef struct NinaOsVm {
    NinaOsNbcImage image;
    NinaOsValue stack[NINAOS_VM_MAX_STACK];
    NinaOsValue locals[NINAOS_NBC2_MAX_LOCALS];
    size_t sp;
    size_t pc;
    size_t steps;
    bool initialized;
    bool halted;
    /* Runtime errors are terminal: reinitialize before running again. */
    bool failed;
    NinaOsVmOutput output;
    void *output_ctx;
} NinaOsVm;

NinaOsStatus vm_init(NinaOsVm *vm, const NinaOsNbcImage *image,
                     NinaOsVmOutput output, void *output_ctx);
/* The input storage must remain alive and unchanged while the VM uses it.
 * vm_run() is terminal on error; call vm_init() again to start a new run. */
NinaOsStatus vm_run(NinaOsVm *vm);

#endif
