#ifndef NINAOS_AB_H
#define NINAOS_AB_H

#include "common.h"

#define NINAOS_AB_METADATA_SIZE 32u
#define NINAOS_AB_SLOT_COUNT 2u
#define NINAOS_AB_MAGIC UINT32_C(0x4d42414e) /* little-endian "NABM" */
#define NINAOS_AB_VERSION 1u

typedef enum {
    NINAOS_AB_EMPTY = 0,
    NINAOS_AB_WRITING = 1,
    NINAOS_AB_VALID = 2,
    NINAOS_AB_SELECTED = 3,
    NINAOS_AB_ROLLED_BACK = 4
} NinaOsAbState;

typedef struct NinaOsAbMetadata {
    uint64_t generation;
    uint32_t image_size;
    uint32_t image_crc;
    uint8_t state;
} NinaOsAbMetadata;

typedef struct NinaOsAbLayout {
    uint32_t flash_capacity;
    uint32_t bootloader_size;
    uint32_t max_image_size;
    uint32_t filesystem_size;
    uint32_t erase_size;
    uint32_t write_size;
    uint32_t slot_size;
} NinaOsAbLayout;

typedef struct NinaOsAbSlot {
    const uint8_t *image;
    uint32_t image_size;
    NinaOsAbMetadata metadata;
} NinaOsAbSlot;

typedef struct NinaOsAb {
    NinaOsAbLayout layout;
    NinaOsAbSlot slots[NINAOS_AB_SLOT_COUNT];
    int selected;
    bool initialized;
} NinaOsAb;

uint32_t ninaos_crc32(const uint8_t *data, size_t length);
/* erase_size must be a nonzero power of two and a multiple of write_size.
 * Generations select boot order only; they are not anti-rollback counters. */
NinaOsStatus ab_layout_init(NinaOsAbLayout *layout, uint32_t flash_capacity,
                            uint32_t bootloader_size,
                            uint32_t max_image_size,
                            uint32_t filesystem_size, uint32_t erase_size,
                            uint32_t write_size);
NinaOsStatus ab_metadata_encode(const NinaOsAbMetadata *metadata,
                                uint8_t out[NINAOS_AB_METADATA_SIZE]);
NinaOsStatus ab_metadata_decode(
    const uint8_t in[NINAOS_AB_METADATA_SIZE], NinaOsAbMetadata *metadata);
NinaOsStatus ab_init(NinaOsAb *ab, const NinaOsAbLayout *layout);
NinaOsStatus ab_set_slot(NinaOsAb *ab, uint8_t slot, const uint8_t *image,
                         uint32_t image_size, uint64_t generation);
NinaOsStatus ab_begin_update(NinaOsAb *ab, uint8_t slot,
                             uint32_t image_size);
NinaOsStatus ab_complete_update(NinaOsAb *ab, uint8_t slot,
                                const uint8_t *image, uint32_t image_size);
NinaOsStatus ab_boot(NinaOsAb *ab);
NinaOsStatus ab_mark_boot_failure(NinaOsAb *ab);

#endif
