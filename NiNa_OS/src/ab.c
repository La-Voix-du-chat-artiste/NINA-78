#include "ninaos/ab.h"

uint32_t ninaos_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = UINT32_C(0xffffffff);
    size_t i;
    if (data == NULL && length != 0) {
        return 0;
    }
    for (i = 0; i < length; i++) {
        unsigned bit;
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            uint32_t mask = (crc & 1u) != 0 ? UINT32_C(0xedb88320) : 0;
            crc = (crc >> 1) ^ mask;
        }
    }
    return crc ^ UINT32_C(0xffffffff);
}

static bool metadata_state_valid(uint8_t state)
{
    return state <= NINAOS_AB_ROLLED_BACK;
}

static bool metadata_fields_valid(const NinaOsAbMetadata *metadata)
{
    if (!metadata_state_valid(metadata->state)) {
        return false;
    }
    if (metadata->state == NINAOS_AB_EMPTY) {
        return metadata->image_size == 0 && metadata->image_crc == 0;
    }
    if (metadata->image_size == 0) {
        return false;
    }
    if (metadata->state == NINAOS_AB_WRITING) {
        return metadata->image_crc == 0;
    }
    return true;
}

NinaOsStatus ab_metadata_encode(const NinaOsAbMetadata *metadata,
                                uint8_t out[NINAOS_AB_METADATA_SIZE])
{
    uint8_t encoded[NINAOS_AB_METADATA_SIZE] = {0};
    uint32_t crc;
    size_t i;
    if (metadata == NULL || out == NULL || !metadata_fields_valid(metadata)) {
        return NINAOS_ERR_INVALID;
    }
    ninaos_write_le32(encoded, NINAOS_AB_MAGIC);
    encoded[4] = (uint8_t)NINAOS_AB_VERSION;
    encoded[5] = 0;
    encoded[6] = NINAOS_AB_METADATA_SIZE;
    encoded[7] = 0;
    ninaos_write_le64(encoded + 8, metadata->generation);
    ninaos_write_le32(encoded + 16, metadata->image_size);
    ninaos_write_le32(encoded + 20, metadata->image_crc);
    encoded[24] = metadata->state;
    crc = ninaos_crc32(encoded, 28);
    ninaos_write_le32(encoded + 28, crc);
    for (i = 0; i < NINAOS_AB_METADATA_SIZE; i++) {
        out[i] = encoded[i];
    }
    return NINAOS_OK;
}

NinaOsStatus ab_metadata_decode(
    const uint8_t in[NINAOS_AB_METADATA_SIZE], NinaOsAbMetadata *metadata)
{
    NinaOsAbMetadata tmp;
    uint8_t canonical[NINAOS_AB_METADATA_SIZE];
    size_t i;
    if (in == NULL || metadata == NULL ||
        ninaos_read_le32(in) != NINAOS_AB_MAGIC ||
        (uint32_t)in[4] != NINAOS_AB_VERSION || in[5] != 0 ||
        (uint32_t)in[6] != NINAOS_AB_METADATA_SIZE || in[7] != 0 ||
        in[25] != 0 || in[26] != 0 || in[27] != 0 ||
        ninaos_read_le32(in + 28) != ninaos_crc32(in, 28)) {
        return NINAOS_ERR_INVALID;
    }
    tmp.generation = ninaos_read_le64(in + 8);
    tmp.image_size = ninaos_read_le32(in + 16);
    tmp.image_crc = ninaos_read_le32(in + 20);
    tmp.state = in[24];
    if (ab_metadata_encode(&tmp, canonical) != NINAOS_OK) {
        return NINAOS_ERR_INVALID;
    }
    for (i = 0; i < NINAOS_AB_METADATA_SIZE; i++) {
        if (in[i] != canonical[i]) {
            return NINAOS_ERR_INVALID;
        }
    }
    *metadata = tmp;
    return NINAOS_OK;
}

NinaOsStatus ab_layout_init(NinaOsAbLayout *layout, uint32_t flash_capacity,
                            uint32_t bootloader_size,
                            uint32_t max_image_size,
                            uint32_t filesystem_size, uint32_t erase_size,
                            uint32_t write_size)
{
    NinaOsAbLayout tmp = {0};
    uint32_t with_metadata;
    uint32_t twice_slots;
    uint32_t used;
    if (layout == NULL || flash_capacity == 0 || bootloader_size == 0 ||
        max_image_size == 0 || erase_size == 0 || write_size == 0 ||
        (erase_size & (erase_size - 1)) != 0 ||
        erase_size % write_size != 0) {
        return NINAOS_ERR_INVALID;
    }
    if (!ninaos_add_u32(max_image_size, NINAOS_AB_METADATA_SIZE,
                        &with_metadata) ||
        !ninaos_align_up_u32(with_metadata, erase_size, &tmp.slot_size) ||
        tmp.slot_size % write_size != 0 ||
        !ninaos_mul_u32(tmp.slot_size, 2, &twice_slots) ||
        !ninaos_add_u32(bootloader_size, twice_slots, &used) ||
        !ninaos_add_u32(used, filesystem_size, &used)) {
        return NINAOS_ERR_OVERFLOW;
    }
    if (used > flash_capacity) {
        return NINAOS_ERR_LIMIT;
    }
    tmp.flash_capacity = flash_capacity;
    tmp.bootloader_size = bootloader_size;
    tmp.max_image_size = max_image_size;
    tmp.filesystem_size = filesystem_size;
    tmp.erase_size = erase_size;
    tmp.write_size = write_size;
    *layout = tmp;
    return NINAOS_OK;
}

NinaOsStatus ab_init(NinaOsAb *ab, const NinaOsAbLayout *layout)
{
    NinaOsAbLayout checked;
    NinaOsStatus status;
    if (ab == NULL || layout == NULL) {
        return NINAOS_ERR_INVALID;
    }
    status = ab_layout_init(&checked, layout->flash_capacity,
                            layout->bootloader_size, layout->max_image_size,
                            layout->filesystem_size, layout->erase_size,
                            layout->write_size);
    if (status != NINAOS_OK || checked.slot_size != layout->slot_size) {
        return status == NINAOS_OK ? NINAOS_ERR_INVALID : status;
    }
    *ab = (NinaOsAb){0};
    ab->layout = *layout;
    ab->selected = -1;
    ab->initialized = true;
    return NINAOS_OK;
}

static bool image_fits(const NinaOsAbLayout *layout, uint32_t image_size)
{
    return layout->slot_size >= NINAOS_AB_METADATA_SIZE &&
           image_size <= layout->slot_size - NINAOS_AB_METADATA_SIZE;
}

NinaOsStatus ab_set_slot(NinaOsAb *ab, uint8_t slot, const uint8_t *image,
                         uint32_t image_size, uint64_t generation)
{
    if (ab == NULL || !ab->initialized || slot >= NINAOS_AB_SLOT_COUNT ||
        image == NULL || image_size == 0 || !image_fits(&ab->layout, image_size) ||
        ab->selected == (int)slot) {
        return NINAOS_ERR_INVALID;
    }
    ab->slots[slot].image = image;
    ab->slots[slot].image_size = image_size;
    ab->slots[slot].metadata.generation = generation;
    ab->slots[slot].metadata.image_size = image_size;
    ab->slots[slot].metadata.image_crc = ninaos_crc32(image, image_size);
    ab->slots[slot].metadata.state = NINAOS_AB_VALID;
    return NINAOS_OK;
}

NinaOsStatus ab_begin_update(NinaOsAb *ab, uint8_t slot,
                             uint32_t image_size)
{
    uint64_t generation = 0;
    uint8_t i;
    if (ab == NULL || !ab->initialized || slot >= NINAOS_AB_SLOT_COUNT ||
        image_size == 0 || !image_fits(&ab->layout, image_size) ||
        ab->selected == (int)slot) {
        return NINAOS_ERR_INVALID;
    }
    for (i = 0; i < NINAOS_AB_SLOT_COUNT; i++) {
        if (ab->slots[i].metadata.generation > generation) {
            generation = ab->slots[i].metadata.generation;
        }
    }
    if (generation == UINT64_MAX) {
        return NINAOS_ERR_OVERFLOW;
    }
    generation++;
    ab->slots[slot].image = NULL;
    ab->slots[slot].image_size = image_size;
    ab->slots[slot].metadata.generation = generation;
    ab->slots[slot].metadata.image_size = image_size;
    ab->slots[slot].metadata.image_crc = 0;
    ab->slots[slot].metadata.state = NINAOS_AB_WRITING;
    return NINAOS_OK;
}

NinaOsStatus ab_complete_update(NinaOsAb *ab, uint8_t slot,
                                const uint8_t *image, uint32_t image_size)
{
    if (ab == NULL || !ab->initialized || slot >= NINAOS_AB_SLOT_COUNT ||
        image == NULL || image_size == 0 ||
        ab->slots[slot].metadata.state != NINAOS_AB_WRITING ||
        ab->slots[slot].metadata.image_size != image_size ||
        !image_fits(&ab->layout, image_size)) {
        return NINAOS_ERR_STATE;
    }
    ab->slots[slot].image = image;
    ab->slots[slot].image_size = image_size;
    ab->slots[slot].metadata.image_crc = ninaos_crc32(image, image_size);
    ab->slots[slot].metadata.state = NINAOS_AB_VALID;
    return NINAOS_OK;
}

static bool slot_image_valid(const NinaOsAbSlot *slot,
                             const NinaOsAbLayout *layout)
{
    if (slot->image == NULL || slot->image_size == 0 ||
        slot->metadata.image_size != slot->image_size ||
        !image_fits(layout, slot->image_size)) {
        return false;
    }
    return ninaos_crc32(slot->image, slot->image_size) ==
           slot->metadata.image_crc;
}

NinaOsStatus ab_boot(NinaOsAb *ab)
{
    bool valid[NINAOS_AB_SLOT_COUNT] = {false, false};
    int best = -1;
    uint8_t i;
    if (ab == NULL || !ab->initialized) {
        return NINAOS_ERR_STATE;
    }
    for (i = 0; i < NINAOS_AB_SLOT_COUNT; i++) {
        NinaOsAbSlot *slot = &ab->slots[i];
        if (slot->metadata.state != NINAOS_AB_VALID &&
            slot->metadata.state != NINAOS_AB_SELECTED) {
            continue;
        }
        if (!slot_image_valid(slot, &ab->layout)) {
            slot->metadata.state = NINAOS_AB_ROLLED_BACK;
            if (ab->selected == (int)i) {
                ab->selected = -1;
            }
            continue;
        }
        valid[i] = true;
        if (best < 0 ||
            slot->metadata.generation > ab->slots[best].metadata.generation ||
            (slot->metadata.generation == ab->slots[best].metadata.generation &&
             i < (uint8_t)best)) {
            best = i;
        }
    }
    if (best < 0) {
        ab->selected = -1;
        return NINAOS_ERR_STATE;
    }
    for (i = 0; i < NINAOS_AB_SLOT_COUNT; i++) {
        if (valid[i]) {
            ab->slots[i].metadata.state = (int)i == best ?
                                          NINAOS_AB_SELECTED : NINAOS_AB_VALID;
        }
    }
    ab->selected = best;
    return NINAOS_OK;
}

NinaOsStatus ab_mark_boot_failure(NinaOsAb *ab)
{
    if (ab == NULL || !ab->initialized || ab->selected < 0 ||
        ab->selected >= (int)NINAOS_AB_SLOT_COUNT) {
        return NINAOS_ERR_STATE;
    }
    ab->slots[ab->selected].metadata.state = NINAOS_AB_ROLLED_BACK;
    ab->selected = -1;
    return ab_boot(ab);
}
