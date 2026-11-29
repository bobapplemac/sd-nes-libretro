#ifndef SDNES_RAM_H
#define SDNES_RAM_H

#include "bus.h"

enum { SDNES_RAM_CAPACITY = 2048 };

typedef struct {
    uint8_t bytes[SDNES_RAM_CAPACITY];
    uint16_t write_address;
    bool write_open;
} SdnesRam;

void sdnes_ram_hold_write(SdnesRam *ram, uint16_t address);
/* A false return means the window closed on undefined bus data. */
bool sdnes_ram_close_write(SdnesRam *ram, SdnesBusSample previous_data);
uint8_t sdnes_ram_read(const SdnesRam *ram, uint16_t address);

#endif
