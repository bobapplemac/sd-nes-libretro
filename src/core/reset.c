#include "reset.h"

void sdnes_reset_request(SdnesReset *reset)
{
    if (reset->released)
        reset->warm_requested = true;
}

bool sdnes_reset_cycle_boundary(SdnesReset *reset)
{
    if (!reset->warm_requested && reset->released)
        return false;

    /* Warm reset lasts from this boundary until the next complete CPU cycle. */
    reset->released = !reset->warm_requested;
    reset->warm_requested = false;
    return true;
}
