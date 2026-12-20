#ifndef NINAOS_NBC_H
#define NINAOS_NBC_H

#include "common.h"

#define NINAOS_NBC2_HEADER_SIZE 32u
#define NINAOS_NBC2_MAX_FILE_SIZE 4096u
#define NINAOS_NBC2_MAX_CODE_WORDS 512u
#define NINAOS_NBC2_MAX_INTS 64u
#define NINAOS_NBC2_MAX_STRINGS 32u
#define NINAOS_NBC2_MAX_STRING_BYTES 128u
#define NINAOS_NBC2_MAX_LOCALS 16u
#define NINAOS_NBC2_ABI_MODEL UINT32_C(0x314f494e) /* little-endian "NIO1" */

typedef enum {
    NINAOS_NBC2_PUSH_INT = 1,
    NINAOS_NBC2_PUSH_NIL = 2,
    NINAOS_NBC2_PUSH_TRUE = 3,
    NINAOS_NBC2_PUSH_FALSE = 4,
    NINAOS_NBC2_PUSH_STR = 5,
    NINAOS_NBC2_LOAD_LOCAL = 6,
    NINAOS_NBC2_STORE_LOCAL = 7,
    NINAOS_NBC2_ADD = 8,
    NINAOS_NBC2_SUB = 9,
    NINAOS_NBC2_MUL = 10,
    NINAOS_NBC2_DIV = 11,
    NINAOS_NBC2_LT = 12,
    NINAOS_NBC2_EQ = 13,
    NINAOS_NBC2_JMP = 14,
    NINAOS_NBC2_JMP_IF_FALSE = 15,
    NINAOS_NBC2_PRINT = 16,
    NINAOS_NBC2_HALT = 17
} NinaOsNbc2Op;

typedef struct NinaOsNbcImage {
    const uint8_t *storage;
    size_t storage_size;
    const uint8_t *int_pool;
    uint32_t int_count;
    const uint8_t *string_pool;
    size_t string_pool_size;
    uint32_t string_count;
    uint32_t string_offsets[NINAOS_NBC2_MAX_STRINGS];
    uint32_t string_lengths[NINAOS_NBC2_MAX_STRINGS];
    const uint8_t *code;
    uint32_t code_words;
    uint32_t local_count;
} NinaOsNbcImage;

/* Validates the complete immutable input before filling *image. The output is
 * changed only on success. All multibyte fields are little-endian. */
NinaOsStatus nbc2_validate(const uint8_t *data, size_t size,
                           NinaOsNbcImage *image);
uint32_t nbc2_operand_count(uint32_t opcode);

#endif
