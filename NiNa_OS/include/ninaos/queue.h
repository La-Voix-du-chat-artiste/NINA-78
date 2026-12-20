#ifndef NINAOS_QUEUE_H
#define NINAOS_QUEUE_H

#include "common.h"

#define NINAOS_QUEUE_CAPACITY_MAX 256

typedef struct NinaOsQueue {
    uint8_t data[NINAOS_QUEUE_CAPACITY_MAX];
    size_t capacity;
    size_t head;
    size_t tail;
    size_t count;
    size_t dropped;
} NinaOsQueue;

/* Host-model ring buffer. Target ports must serialize producer/consumer
 * access with their interrupt masking or an equivalent critical section. */
NinaOsStatus queue_init(NinaOsQueue *queue, size_t capacity);
NinaOsStatus queue_push(NinaOsQueue *queue, uint8_t byte);
NinaOsStatus queue_pop(NinaOsQueue *queue, uint8_t *out);

#endif
