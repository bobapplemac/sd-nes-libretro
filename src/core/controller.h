#ifndef SDNES_CONTROLLER_H
#define SDNES_CONTROLLER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t buttons; /* Set bits in A, B, Select, Start, Up, Down, Left, Right order. */
    uint8_t shift_register;
    bool previous_parallel_load;
    bool was_selected;
} SdnesController;

void sdnes_controller_power(SdnesController *controller);
void sdnes_controller_settle(SdnesController *controller, bool parallel_load, bool selected);
bool sdnes_controller_serial_data_n(const SdnesController *controller);

#endif
