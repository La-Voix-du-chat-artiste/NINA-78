#include "ninaos/nbc.h"

static uint32_t read_le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static bool available(size_t offset, size_t amount, size_t size)
{
    return offset <= size && amount <= size - offset;
}

uint32_t nbc2_operand_count(uint32_t opcode)
{
    switch (opcode) {
    case NINAOS_NBC2_PUSH_INT:
    case NINAOS_NBC2_PUSH_STR:
    case NINAOS_NBC2_LOAD_LOCAL:
    case NINAOS_NBC2_STORE_LOCAL:
    case NINAOS_NBC2_JMP:
    case NINAOS_NBC2_JMP_IF_FALSE:
        return 1;
    case NINAOS_NBC2_PUSH_NIL:
    case NINAOS_NBC2_PUSH_TRUE:
    case NINAOS_NBC2_PUSH_FALSE:
    case NINAOS_NBC2_ADD:
    case NINAOS_NBC2_SUB:
    case NINAOS_NBC2_MUL:
    case NINAOS_NBC2_DIV:
    case NINAOS_NBC2_LT:
    case NINAOS_NBC2_EQ:
    case NINAOS_NBC2_PRINT:
    case NINAOS_NBC2_HALT:
        return 0;
    default:
        return UINT32_MAX;
    }
}

NinaOsStatus nbc2_validate(const uint8_t *data, size_t size,
                           NinaOsNbcImage *image)
{
    NinaOsNbcImage tmp = {0};
    uint8_t starts[NINAOS_NBC2_MAX_CODE_WORDS] = {0};
    size_t cursor;
    size_t string_pool_start;
    size_t code_start;
    size_t int_bytes;
    size_t code_bytes;
    uint32_t version;
    uint32_t header_size;
    uint32_t i;
    size_t pc;
    bool saw_halt = false;

    if (image == NULL || data == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (size > NINAOS_NBC2_MAX_FILE_SIZE) {
        return NINAOS_ERR_LIMIT;
    }
    if (size < NINAOS_NBC2_HEADER_SIZE || data[0] != 'N' ||
        data[1] != 'B' || data[2] != 'C' || data[3] != '2') {
        return NINAOS_ERR_INVALID;
    }
    version = read_le16(data + 4);
    header_size = read_le16(data + 6);
    if (version != 2 || header_size != NINAOS_NBC2_HEADER_SIZE ||
        ninaos_read_le32(data + 8) != NINAOS_NBC2_ABI_MODEL ||
        ninaos_read_le32(data + 12) != 0) {
        return NINAOS_ERR_INVALID;
    }

    tmp.code_words = ninaos_read_le32(data + 16);
    tmp.int_count = ninaos_read_le32(data + 20);
    tmp.string_count = ninaos_read_le32(data + 24);
    tmp.local_count = ninaos_read_le32(data + 28);
    if (tmp.code_words == 0 ||
        tmp.code_words > NINAOS_NBC2_MAX_CODE_WORDS ||
        tmp.int_count > NINAOS_NBC2_MAX_INTS ||
        tmp.string_count > NINAOS_NBC2_MAX_STRINGS ||
        tmp.local_count > NINAOS_NBC2_MAX_LOCALS) {
        return NINAOS_ERR_LIMIT;
    }

    if (!ninaos_mul_size((size_t)tmp.int_count, 8, &int_bytes)) {
        return NINAOS_ERR_OVERFLOW;
    }
    cursor = NINAOS_NBC2_HEADER_SIZE;
    if (!ninaos_add_size(cursor, int_bytes, &cursor) || cursor > size) {
        return NINAOS_ERR_INVALID;
    }
    string_pool_start = cursor;
    tmp.int_pool = data + NINAOS_NBC2_HEADER_SIZE;
    tmp.string_pool = data + string_pool_start;

    for (i = 0; i < tmp.string_count; i++) {
        uint32_t length;
        if (!available(cursor, 4, size)) {
            return NINAOS_ERR_INVALID;
        }
        length = ninaos_read_le32(data + cursor);
        cursor += 4;
        if (length > NINAOS_NBC2_MAX_STRING_BYTES ||
            !available(cursor, (size_t)length, size)) {
            return NINAOS_ERR_INVALID;
        }
        tmp.string_offsets[i] = (uint32_t)(cursor - string_pool_start);
        tmp.string_lengths[i] = length;
        cursor += (size_t)length;
    }
    tmp.string_pool_size = cursor - string_pool_start;

    {
        uint32_t aligned;
        if (!ninaos_align_up_u32((uint32_t)cursor, 4, &aligned)) {
            return NINAOS_ERR_OVERFLOW;
        }
        code_start = (size_t)aligned;
    }
    if (!available(cursor, code_start - cursor, size)) {
        return NINAOS_ERR_INVALID;
    }
    for (i = (uint32_t)cursor; i < (uint32_t)code_start; i++) {
        if (data[i] != 0) {
            return NINAOS_ERR_INVALID;
        }
    }
    if (!ninaos_mul_size((size_t)tmp.code_words, 4, &code_bytes) ||
        !available(code_start, code_bytes, size) ||
        code_bytes != size - code_start) {
        return NINAOS_ERR_INVALID;
    }
    tmp.code = data + code_start;
    tmp.storage = data;
    tmp.storage_size = size;

    pc = 0;
    while (pc < (size_t)tmp.code_words) {
        uint32_t opcode;
        uint32_t operands;
        uint32_t operand_index;
        starts[pc] = 1;
        opcode = ninaos_read_le32(tmp.code + pc * 4);
        operands = nbc2_operand_count(opcode);
        if (operands == UINT32_MAX ||
            (size_t)operands > (size_t)tmp.code_words - pc - 1) {
            return NINAOS_ERR_INVALID;
        }
        for (operand_index = 0; operand_index < operands; operand_index++) {
            uint32_t value = ninaos_read_le32(
                tmp.code + (pc + 1 + operand_index) * 4);
            switch (opcode) {
            case NINAOS_NBC2_PUSH_INT:
                if (value >= tmp.int_count) {
                    return NINAOS_ERR_INVALID;
                }
                break;
            case NINAOS_NBC2_PUSH_STR:
                if (value >= tmp.string_count) {
                    return NINAOS_ERR_INVALID;
                }
                break;
            case NINAOS_NBC2_LOAD_LOCAL:
            case NINAOS_NBC2_STORE_LOCAL:
                if (value >= tmp.local_count) {
                    return NINAOS_ERR_INVALID;
                }
                break;
            default:
                break;
            }
        }
        if (opcode == NINAOS_NBC2_HALT) {
            if (pc + 1 != (size_t)tmp.code_words) {
                return NINAOS_ERR_INVALID;
            }
            saw_halt = true;
            pc++;
            break;
        }
        pc += 1 + (size_t)operands;
    }
    if (!saw_halt || pc != (size_t)tmp.code_words) {
        return NINAOS_ERR_INVALID;
    }

    pc = 0;
    while (pc < (size_t)tmp.code_words) {
        uint32_t opcode = ninaos_read_le32(tmp.code + pc * 4);
        uint32_t operands = nbc2_operand_count(opcode);
        if (opcode == NINAOS_NBC2_JMP ||
            opcode == NINAOS_NBC2_JMP_IF_FALSE) {
            int32_t delta = ninaos_read_le_i32(
                tmp.code + (pc + 1) * 4);
            int64_t target = (int64_t)(pc + 1 + (size_t)operands) +
                             (int64_t)delta;
            if (target < 0 || target >= (int64_t)tmp.code_words ||
                starts[(size_t)target] == 0) {
                return NINAOS_ERR_INVALID;
            }
        }
        pc += 1 + (size_t)operands;
    }

    *image = tmp;
    return NINAOS_OK;
}
