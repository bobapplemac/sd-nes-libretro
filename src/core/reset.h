#ifndef SDNES_RESET_H
#define SDNES_RESET_H

#include <stdbool.h>

/* All-zero state holds the shared reset line low at power-on. */
typedef struct {
    bool released;
    bool warm_requested;
} SdnesReset;

void sdnes_reset_request(SdnesReset *reset);
/* Return true when the reset line changed at a completed CPU cycle. */
bool sdnes_reset_cycle_boundary(SdnesReset *reset);

#endif
