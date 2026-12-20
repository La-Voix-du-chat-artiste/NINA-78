#ifndef NINAOS_UART_H
#define NINAOS_UART_H

#include "platform.h"
#include "queue.h"

typedef struct NinaOsUart {
    const NinaOsHal *hal;
    NinaOsQueue rx;
    bool in_isr;
    uint32_t framing_errors;
} NinaOsUart;

NinaOsStatus uart_init(NinaOsUart *uart, const NinaOsHal *hal,
                       size_t capacity);
NinaOsStatus uart_write(NinaOsUart *uart, const uint8_t *data, size_t length);
NinaOsStatus uart_rx_isr(NinaOsUart *uart);
NinaOsStatus uart_read(NinaOsUart *uart, uint8_t *out, size_t capacity,
                       size_t *length);

#endif
