#include "ninaos/queue.h"

static bool queue_valid(const NinaOsQueue *queue)
{
    size_t distance;
    if (queue == NULL || queue->capacity == 0 ||
        queue->capacity > NINAOS_QUEUE_CAPACITY_MAX ||
        queue->head >= queue->capacity || queue->tail >= queue->capacity ||
        queue->count > queue->capacity) {
        return false;
    }
    distance = (queue->tail + queue->capacity - queue->head) %
               queue->capacity;
    /* Empty and full both have head == tail; their count distinguishes them.
     * For a partial queue, count must equal the forward head-to-tail distance.
     * This also detects many torn host-side updates before they are used. */
    if (queue->count == 0 || queue->count == queue->capacity) {
        return queue->head == queue->tail;
    }
    return queue->count == distance;
}

NinaOsStatus queue_init(NinaOsQueue *queue, size_t capacity)
{
    if (queue == NULL || capacity == 0 ||
        capacity > NINAOS_QUEUE_CAPACITY_MAX) {
        return NINAOS_ERR_INVALID;
    }
    *queue = (NinaOsQueue){0};
    queue->capacity = capacity;
    return NINAOS_OK;
}

NinaOsStatus queue_push(NinaOsQueue *queue, uint8_t byte)
{
    size_t next;
    if (!queue_valid(queue)) {
        return NINAOS_ERR_STATE;
    }
    if (queue->count == queue->capacity) {
        if (queue->dropped < SIZE_MAX) {
            queue->dropped++;
        }
        return NINAOS_ERR_LIMIT;
    }
    queue->data[queue->tail] = byte;
    next = queue->tail + 1;
    if (next == queue->capacity) {
        next = 0;
    }
    queue->tail = next;
    queue->count++;
    return NINAOS_OK;
}

NinaOsStatus queue_pop(NinaOsQueue *queue, uint8_t *out)
{
    uint8_t byte;
    if (!queue_valid(queue) || out == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (queue->count == 0) {
        return NINAOS_ERR_LIMIT;
    }
    byte = queue->data[queue->head];
    queue->head++;
    if (queue->head == queue->capacity) {
        queue->head = 0;
    }
    queue->count--;
    *out = byte;
    return NINAOS_OK;
}
