#include "ninaos/uart.h"

NinaOsStatus uart_init(NinaOsUart *uart, const NinaOsHal *hal,
                       size_t capacity)
{
    NinaOsStatus status;
    if (uart == NULL || hal == NULL || hal->uart_read == NULL ||
        hal->uart_write == NULL) {
        return NINAOS_ERR_INVALID;
    }
    status = queue_init(&uart->rx, capacity);
    if (status != NINAOS_OK) {
        return status;
    }
    uart->hal = hal;
    uart->in_isr = false;
    uart->framing_errors = 0;
    return NINAOS_OK;
}

NinaOsStatus uart_write(NinaOsUart *uart, const uint8_t *data, size_t length)
{
    if (uart == NULL || uart->hal == NULL ||
        uart->hal->uart_write == NULL || (length != 0 && data == NULL)) {
        return NINAOS_ERR_INVALID;
    }
    return uart->hal->uart_write(uart->hal->ctx, data, length);
}

NinaOsStatus uart_rx_isr(NinaOsUart *uart)
{
    uint8_t buffer[32];
    size_t length = 0;
    size_t i;
    NinaOsStatus status;

    if (uart == NULL || uart->hal == NULL ||
        uart->hal->uart_read == NULL || uart->in_isr) {
        return NINAOS_ERR_STATE;
    }
    uart->in_isr = true;
    status = uart->hal->uart_read(uart->hal->ctx, buffer, sizeof(buffer),
                                  &length);
    if (status != NINAOS_OK) {
        uart->in_isr = false;
        if (uart->framing_errors < UINT32_MAX) {
            uart->framing_errors++;
        }
        return status;
    }
    if (length > sizeof(buffer)) {
        uart->in_isr = false;
        return NINAOS_ERR_IO;
    }
    for (i = 0; i < length; i++) {
        /* Full queues preserve old bytes and count each dropped new byte. */
        (void)queue_push(&uart->rx, buffer[i]);
    }
    uart->in_isr = false;
    return NINAOS_OK;
}

NinaOsStatus uart_read(NinaOsUart *uart, uint8_t *out, size_t capacity,
                       size_t *length)
{
    size_t count = 0;
    if (uart == NULL || length == NULL || (capacity != 0 && out == NULL)) {
        return NINAOS_ERR_INVALID;
    }
    while (count < capacity) {
        uint8_t byte;
        NinaOsStatus status = queue_pop(&uart->rx, &byte);
        if (status == NINAOS_ERR_LIMIT) {
            break;
        }
        if (status != NINAOS_OK) {
            return status;
        }
        out[count++] = byte;
    }
    *length = count;
    return NINAOS_OK;
}
