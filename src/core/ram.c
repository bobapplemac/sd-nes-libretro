#include "ram.h"

void sdnes_ram_hold_write(SdnesRam *ram, uint16_t address)
{
    ram->write_address = (uint16_t)(address & (SDNES_RAM_CAPACITY - 1u));
    ram->write_open = true;
}

bool sdnes_ram_close_write(SdnesRam *ram, SdnesBusSample previous_data)
{
    if (!ram->write_open)
        return true;
    /* A closing window can perform at most one write, even after a fault. */
    ram->write_open = false;
    if (previous_data.known != UINT8_MAX)
        return false;
    ram->bytes[ram->write_address] = previous_data.value;
    return true;
}

uint8_t sdnes_ram_read(const SdnesRam *ram, uint16_t address)
{
    return ram->bytes[address & (SDNES_RAM_CAPACITY - 1u)];
}
