#include "ninaos/vm.h"

static NinaOsValue nil_value(void)
{
    NinaOsValue value = {0};
    value.tag = NINAOS_VALUE_NIL;
    return value;
}

static NinaOsValue bool_value(bool boolean)
{
    NinaOsValue value = {0};
    value.tag = NINAOS_VALUE_BOOL;
    value.as.boolean = boolean;
    return value;
}

static NinaOsValue int_value(int64_t integer)
{
    NinaOsValue value = {0};
    value.tag = NINAOS_VALUE_INT;
    value.as.integer = integer;
    return value;
}

static bool push_value(NinaOsVm *vm, NinaOsValue value)
{
    if (vm->sp >= NINAOS_VM_MAX_STACK) {
        return false;
    }
    vm->stack[vm->sp++] = value;
    return true;
}

static bool pop_value(NinaOsVm *vm, NinaOsValue *out)
{
    if (out == NULL || vm->sp == 0) {
        return false;
    }
    *out = vm->stack[--vm->sp];
    return true;
}

static bool truthy(NinaOsValue value)
{
    if (value.tag == NINAOS_VALUE_NIL) {
        return false;
    }
    if (value.tag == NINAOS_VALUE_BOOL) {
        return value.as.boolean;
    }
    return true;
}

static int64_t raw_to_i64(uint64_t raw)
{
    if (raw <= (uint64_t)INT64_MAX) {
        return (int64_t)raw;
    }
    return -1 - (int64_t)(UINT64_MAX - raw);
}

static bool checked_add_i64(int64_t a, int64_t b, int64_t *out)
{
    if ((b > 0 && a > INT64_MAX - b) ||
        (b < 0 && a < INT64_MIN - b)) {
        return false;
    }
    *out = a + b;
    return true;
}

static bool checked_sub_i64(int64_t a, int64_t b, int64_t *out)
{
    if ((b < 0 && a > INT64_MAX + b) ||
        (b > 0 && a < INT64_MIN + b)) {
        return false;
    }
    *out = a - b;
    return true;
}

static bool checked_mul_i64(int64_t a, int64_t b, int64_t *out)
{
    if (a == 0 || b == 0) {
        *out = 0;
        return true;
    }
    if (a > 0) {
        if (b > 0) {
            if (a > INT64_MAX / b) {
                return false;
            }
        } else if (b < INT64_MIN / a) {
            return false;
        }
    } else if (b > 0) {
        if (a < INT64_MIN / b) {
            return false;
        }
    } else if (b < INT64_MAX / a) {
        return false;
    }
    *out = a * b;
    return true;
}

static bool string_equal(NinaOsValue a, NinaOsValue b)
{
    uint32_t i;
    if (a.as.string.length != b.as.string.length) {
        return false;
    }
    for (i = 0; i < a.as.string.length; i++) {
        if (a.as.string.data[i] != b.as.string.data[i]) {
            return false;
        }
    }
    return true;
}

static bool value_equal(NinaOsValue a, NinaOsValue b)
{
    if (a.tag != b.tag) {
        return false;
    }
    switch (a.tag) {
    case NINAOS_VALUE_NIL:
        return true;
    case NINAOS_VALUE_BOOL:
        return a.as.boolean == b.as.boolean;
    case NINAOS_VALUE_INT:
        return a.as.integer == b.as.integer;
    case NINAOS_VALUE_STRING:
        return string_equal(a, b);
    default:
        return false;
    }
}

static NinaOsStatus binary_arithmetic(NinaOsVm *vm, uint32_t opcode)
{
    NinaOsValue rhs;
    NinaOsValue lhs;
    int64_t a;
    int64_t b;
    int64_t result = 0;
    bool ok = false;

    if (!pop_value(vm, &rhs) || !pop_value(vm, &lhs)) {
        return NINAOS_ERR_INVALID;
    }
    if (lhs.tag != NINAOS_VALUE_INT || rhs.tag != NINAOS_VALUE_INT) {
        return NINAOS_ERR_TYPE;
    }
    a = lhs.as.integer;
    b = rhs.as.integer;
    switch (opcode) {
    case NINAOS_NBC2_ADD:
        ok = checked_add_i64(a, b, &result);
        break;
    case NINAOS_NBC2_SUB:
        ok = checked_sub_i64(a, b, &result);
        break;
    case NINAOS_NBC2_MUL:
        ok = checked_mul_i64(a, b, &result);
        break;
    case NINAOS_NBC2_DIV:
        if (b == 0) {
            return NINAOS_ERR_INVALID;
        }
        if (a == INT64_MIN && b == -1) {
            return NINAOS_ERR_OVERFLOW;
        }
        result = a / b;
        ok = true;
        break;
    default:
        return NINAOS_ERR_UNSUPPORTED;
    }
    if (!ok) {
        return NINAOS_ERR_OVERFLOW;
    }
    return push_value(vm, int_value(result)) ? NINAOS_OK : NINAOS_ERR_LIMIT;
}

static NinaOsStatus binary_comparison(NinaOsVm *vm, uint32_t opcode)
{
    NinaOsValue rhs;
    NinaOsValue lhs;
    bool result = false;

    if (!pop_value(vm, &rhs) || !pop_value(vm, &lhs)) {
        return NINAOS_ERR_INVALID;
    }
    if (opcode == NINAOS_NBC2_EQ) {
        /* Equality is total: values of different tags are simply unequal,
         * matching the hosted NINA-78 value semantics. */
        result = value_equal(lhs, rhs);
    } else {
        if (lhs.tag != rhs.tag) {
            return NINAOS_ERR_TYPE;
        }
        if (lhs.tag == NINAOS_VALUE_INT) {
            result = lhs.as.integer < rhs.as.integer;
        } else if (lhs.tag == NINAOS_VALUE_BOOL) {
            result = !lhs.as.boolean && rhs.as.boolean;
        } else {
            return NINAOS_ERR_TYPE;
        }
    }
    return push_value(vm, bool_value(result)) ? NINAOS_OK : NINAOS_ERR_LIMIT;
}

static NinaOsStatus jump_target(const NinaOsVm *vm, size_t next_pc,
                                size_t *target)
{
    /* All jump opcodes in this reduced format have one operand. next_pc is
     * the instruction after that operand, so the delta is at next_pc - 1. */
    int32_t delta = ninaos_read_le_i32(
        vm->image.code + (next_pc - 1) * 4);
    int64_t absolute = (int64_t)next_pc + (int64_t)delta;
    if (target == NULL || absolute < 0 ||
        absolute >= (int64_t)vm->image.code_words) {
        return NINAOS_ERR_INVALID;
    }
    *target = (size_t)absolute;
    return NINAOS_OK;
}

NinaOsStatus vm_init(NinaOsVm *vm, const NinaOsNbcImage *image,
                     NinaOsVmOutput output, void *output_ctx)
{
    NinaOsNbcImage checked;
    NinaOsStatus status;
    if (vm == NULL || image == NULL) {
        return NINAOS_ERR_INVALID;
    }
    status = nbc2_validate(image->storage, image->storage_size, &checked);
    if (status != NINAOS_OK) {
        return status;
    }
    *vm = (NinaOsVm){0};
    vm->image = checked;
    vm->initialized = true;
    vm->output = output;
    vm->output_ctx = output_ctx;
    return NINAOS_OK;
}

static NinaOsStatus vm_run_inner(NinaOsVm *vm)
{
    if (vm == NULL || !vm->initialized || vm->halted || vm->failed) {
        return NINAOS_ERR_STATE;
    }
    while (vm->pc < (size_t)vm->image.code_words) {
        uint32_t opcode;
        uint32_t operands;
        size_t next_pc;
        NinaOsStatus status = NINAOS_OK;

        if (vm->steps >= NINAOS_VM_MAX_STEPS) {
            return NINAOS_ERR_LIMIT;
        }
        vm->steps++;
        opcode = ninaos_read_le32(vm->image.code + vm->pc * 4);
        operands = nbc2_operand_count(opcode);
        if (operands == UINT32_MAX ||
            (size_t)operands > (size_t)vm->image.code_words - vm->pc - 1) {
            return NINAOS_ERR_INVALID;
        }
        next_pc = vm->pc + 1 + (size_t)operands;

        switch (opcode) {
        case NINAOS_NBC2_PUSH_INT: {
            uint32_t index = ninaos_read_le32(vm->image.code +
                                               (vm->pc + 1) * 4);
            if (index >= vm->image.int_count) {
                return NINAOS_ERR_INVALID;
            }
            if (!push_value(vm, int_value(raw_to_i64(ninaos_read_le64(
                    vm->image.int_pool + (size_t)index * 8))))) {
                return NINAOS_ERR_LIMIT;
            }
            break;
        }
        case NINAOS_NBC2_PUSH_NIL:
            if (!push_value(vm, nil_value())) {
                return NINAOS_ERR_LIMIT;
            }
            break;
        case NINAOS_NBC2_PUSH_TRUE:
            if (!push_value(vm, bool_value(true))) {
                return NINAOS_ERR_LIMIT;
            }
            break;
        case NINAOS_NBC2_PUSH_FALSE:
            if (!push_value(vm, bool_value(false))) {
                return NINAOS_ERR_LIMIT;
            }
            break;
        case NINAOS_NBC2_PUSH_STR: {
            uint32_t index = ninaos_read_le32(vm->image.code +
                                               (vm->pc + 1) * 4);
            NinaOsValue value = {0};
            uint32_t offset;
            uint32_t length;
            if (index >= vm->image.string_count) {
                return NINAOS_ERR_INVALID;
            }
            offset = vm->image.string_offsets[index];
            length = vm->image.string_lengths[index];
            if (offset > vm->image.string_pool_size ||
                length > vm->image.string_pool_size - offset) {
                return NINAOS_ERR_INVALID;
            }
            value.tag = NINAOS_VALUE_STRING;
            value.as.string.data = vm->image.string_pool + offset;
            value.as.string.length = length;
            if (!push_value(vm, value)) {
                return NINAOS_ERR_LIMIT;
            }
            break;
        }
        case NINAOS_NBC2_LOAD_LOCAL: {
            uint32_t slot = ninaos_read_le32(vm->image.code +
                                              (vm->pc + 1) * 4);
            if (slot >= vm->image.local_count ||
                !push_value(vm, vm->locals[slot])) {
                return slot >= vm->image.local_count ? NINAOS_ERR_INVALID :
                                                       NINAOS_ERR_LIMIT;
            }
            break;
        }
        case NINAOS_NBC2_STORE_LOCAL: {
            uint32_t slot = ninaos_read_le32(vm->image.code +
                                              (vm->pc + 1) * 4);
            NinaOsValue value;
            if (slot >= vm->image.local_count) {
                return NINAOS_ERR_INVALID;
            }
            if (!pop_value(vm, &value)) {
                return NINAOS_ERR_INVALID;
            }
            vm->locals[slot] = value;
            break;
        }
        case NINAOS_NBC2_ADD:
        case NINAOS_NBC2_SUB:
        case NINAOS_NBC2_MUL:
        case NINAOS_NBC2_DIV:
            status = binary_arithmetic(vm, opcode);
            break;
        case NINAOS_NBC2_LT:
        case NINAOS_NBC2_EQ:
            status = binary_comparison(vm, opcode);
            break;
        case NINAOS_NBC2_JMP: {
            size_t target;
            status = jump_target(vm, next_pc, &target);
            if (status == NINAOS_OK) {
                vm->pc = target;
                continue;
            }
            break;
        }
        case NINAOS_NBC2_JMP_IF_FALSE: {
            NinaOsValue condition;
            size_t target;
            if (!pop_value(vm, &condition)) {
                return NINAOS_ERR_INVALID;
            }
            status = jump_target(vm, next_pc, &target);
            if (status == NINAOS_OK && !truthy(condition)) {
                vm->pc = target;
                continue;
            }
            break;
        }
        case NINAOS_NBC2_PRINT: {
            NinaOsValue value;
            if (!pop_value(vm, &value)) {
                return NINAOS_ERR_INVALID;
            }
            if (vm->output != NULL) {
                status = vm->output(vm->output_ctx, &value);
            }
            break;
        }
        case NINAOS_NBC2_HALT:
            vm->halted = true;
            return NINAOS_OK;
        default:
            return NINAOS_ERR_UNSUPPORTED;
        }
        if (status != NINAOS_OK) {
            return status;
        }
        vm->pc = next_pc;
    }
    return NINAOS_ERR_STATE;
}

NinaOsStatus vm_run(NinaOsVm *vm)
{
    NinaOsStatus status;
    if (vm == NULL || !vm->initialized || vm->halted || vm->failed) {
        return NINAOS_ERR_STATE;
    }
    status = vm_run_inner(vm);
    if (status != NINAOS_OK) {
        /* Do not retry an instruction after its operands or output side
         * effects have already changed the VM state. */
        vm->failed = true;
    }
    return status;
}
