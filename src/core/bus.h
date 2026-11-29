#ifndef SDNES_BUS_H
#define SDNES_BUS_H

#include <stdbool.h>
#include <stdint.h>

enum {
    SDNES_BUS_RELEASED = -1,
    SDNES_CONTROLLER_DRIVE_MASK = 0x1f
};

typedef struct {
    uint8_t value;
    uint8_t driven;
    uint8_t known;
    uint8_t conflict;
} SdnesBusSample;

typedef struct {
    SdnesBusSample sample;
    int chip_drive;
    int external_drive;
    int controller_drive;
    bool retains_data;
    uint8_t retained;
    bool resolution_pending;
    uint8_t resolved_low_dominant;
} SdnesBus;

void sdnes_bus_power(SdnesBus *bus, bool retains_data, uint8_t initial_data);
/* Chip and external drives are a byte or SDNES_BUS_RELEASED. The controller
   port drives only D0-D4, with either 0 or 1, or releases all five lines. */
void sdnes_bus_set_chip(SdnesBus *bus, int drive);
void sdnes_bus_set_external(SdnesBus *bus, int drive);
void sdnes_bus_set_controller(SdnesBus *bus, int drive);
void sdnes_bus_resolve(SdnesBus *bus, uint8_t low_dominant);
void sdnes_bus_retain_transfer(SdnesBus *bus, bool retain_controller_bits);

#endif
