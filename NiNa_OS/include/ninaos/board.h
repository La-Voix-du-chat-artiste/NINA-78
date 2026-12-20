#ifndef NINAOS_BOARD_H
#define NINAOS_BOARD_H

#include "platform.h"

typedef struct NinaOsBoard {
    const NinaOsHal *hal;
    bool led_on;
    bool initialized;
} NinaOsBoard;

NinaOsStatus ninaos_board_init(NinaOsBoard *board, const NinaOsHal *hal);
NinaOsStatus ninaos_board_bringup(NinaOsBoard *board);

#endif
