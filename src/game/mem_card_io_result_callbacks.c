#include "../types.h"
#include "mem_card.h"
#include "mem_card_io_result_callbacks.h"

PSXLONG MemCard_SetIOResultCompleteCB(void)
{
    gMemCard_nIOResult = 0;
    return 0;
}

PSXLONG MemCard_SetIOResultTimeoutCB(void)
{
    gMemCard_nIOResult = 1;
    return 0;
}

PSXLONG MemCard_SetIOResultErrorCB(void)
{
    gMemCard_nIOResult = 2;
    return 0;
}

PSXLONG MemCard_SetIOResultNewCardCB(void)
{
    gMemCard_nIOResult = 3;
    return 0;
}
