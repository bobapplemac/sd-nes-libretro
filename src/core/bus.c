#include "bus.h"

void sdnes_bus_power(SdnesBus *bus, bool retains_data, uint8_t initial_data)
{
    uint8_t retained = retains_data ? initial_data : 0;
    *bus = (SdnesBus){
        .sample = {.value = retained, .known = retains_data ? UINT8_MAX : 0},
        .chip_drive = SDNES_BUS_RELEASED,
        .external_drive = SDNES_BUS_RELEASED,
        .controller_drive = SDNES_BUS_RELEASED,
        .retains_data = retains_data,
        .retained = retained,
        .resolution_pending = true
    };
}

static void set_drive(SdnesBus *bus, int *drive, int value)
{
    if (*drive != value) {
        *drive = value;
        bus->resolution_pending = true;
    }
}

void sdnes_bus_set_chip(SdnesBus *bus, int drive)
{
    set_drive(bus, &bus->chip_drive, drive);
}

void sdnes_bus_set_external(SdnesBus *bus, int drive)
{
    set_drive(bus, &bus->external_drive, drive);
}

void sdnes_bus_set_controller(SdnesBus *bus, int drive)
{
    set_drive(bus, &bus->controller_drive, drive);
}

void sdnes_bus_resolve(SdnesBus *bus, uint8_t low_dominant)
{
    /* The previous sample remains available to the closing transfer until
       settlement, including when the drivers have already changed. */
    if (!bus->resolution_pending && bus->resolved_low_dominant == low_dominant)
        return;

    unsigned int high = 0;
    unsigned int low = 0;
    if (bus->chip_drive != SDNES_BUS_RELEASED) {
        high |= (unsigned int)bus->chip_drive;
        low |= (unsigned int)bus->chip_drive ^ UINT8_MAX;
    }
    if (bus->external_drive != SDNES_BUS_RELEASED) {
        high |= (unsigned int)bus->external_drive;
        low |= (unsigned int)bus->external_drive ^ UINT8_MAX;
    }
    if (bus->controller_drive != SDNES_BUS_RELEASED) {
        high |= (unsigned int)bus->controller_drive;
        low |= (unsigned int)bus->controller_drive ^ SDNES_CONTROLLER_DRIVE_MASK;
    }

    unsigned int driven = high | low;
    unsigned int conflict = high & low;
    unsigned int unresolved = conflict & ~(unsigned int)low_dominant;
    unsigned int known_driven = driven & ~unresolved;
    unsigned int known_open = bus->retains_data ? ~driven & UINT8_MAX : 0;
    bus->sample = (SdnesBusSample){
        .value = (uint8_t)((high & ~low & known_driven) | (bus->retained & known_open)),
        .driven = (uint8_t)driven,
        .known = (uint8_t)(known_driven | known_open),
        .conflict = (uint8_t)conflict
    };
    bus->resolution_pending = false;
    bus->resolved_low_dominant = low_dominant;
}

void sdnes_bus_retain_transfer(SdnesBus *bus, bool retain_controller_bits)
{
    /* Only known driven bits refresh. During a qualified DMA/controller
       overlap the retained controller bits can differ from the bus value. */
    unsigned int refresh = bus->sample.driven & bus->sample.known;
    unsigned int from_controller = 0;
    unsigned int controller_value = 0;
    if (retain_controller_bits && bus->controller_drive != SDNES_BUS_RELEASED) {
        from_controller = refresh & SDNES_CONTROLLER_DRIVE_MASK;
        controller_value = (unsigned int)bus->controller_drive;
    }
    bus->retained = (uint8_t)((bus->retained & ~refresh) |
                              (bus->sample.value & refresh & ~from_controller) |
                              (controller_value & from_controller));
}
