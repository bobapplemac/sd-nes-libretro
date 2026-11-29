#include "controller.h"

void sdnes_controller_power(SdnesController *controller)
{
    *controller = (SdnesController){.shift_register = UINT8_MAX};
}

void sdnes_controller_settle(SdnesController *controller, bool parallel_load, bool selected)
{
    /* The 4021 receives active-low button inputs. The end of a selected read
       clocks the register and shifts raw low into its highest bit. */
    if (parallel_load || controller->previous_parallel_load)
        controller->shift_register = (uint8_t)(controller->buttons ^ UINT8_MAX);
    else if (controller->was_selected && !selected)
        controller->shift_register >>= 1;

    controller->previous_parallel_load = parallel_load;
    controller->was_selected = selected;
}

bool sdnes_controller_serial_data_n(const SdnesController *controller)
{
    return (controller->shift_register & 1u) != 0;
}
