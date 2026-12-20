#include "ninaos/board.h"

NinaOsStatus ninaos_board_init(NinaOsBoard *board, const NinaOsHal *hal)
{
    if (board == NULL || hal == NULL || hal->led_write == NULL ||
        hal->uart_write == NULL) {
        return NINAOS_ERR_INVALID;
    }
    *board = (NinaOsBoard){0};
    board->hal = hal;
    board->initialized = true;
    return NINAOS_OK;
}

NinaOsStatus ninaos_board_bringup(NinaOsBoard *board)
{
    static const uint8_t hello[] = {'h', 'e', 'l', 'l', 'o', '\n'};
    NinaOsStatus status;
    NinaOsStatus off_status;

    if (board == NULL || !board->initialized || board->hal == NULL ||
        board->hal->led_write == NULL || board->hal->uart_write == NULL) {
        return NINAOS_ERR_STATE;
    }
    status = board->hal->led_write(board->hal->ctx, true);
    if (status != NINAOS_OK) {
        return status;
    }
    board->led_on = true;
    status = board->hal->uart_write(board->hal->ctx, hello, sizeof(hello));
    off_status = board->hal->led_write(board->hal->ctx, false);
    if (off_status == NINAOS_OK) {
        board->led_on = false;
    }
    if (status != NINAOS_OK) {
        return status;
    }
    return off_status;
}
