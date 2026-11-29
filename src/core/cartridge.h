#ifndef SDNES_CARTRIDGE_H
#define SDNES_CARTRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SdnesCartridge SdnesCartridge;

typedef enum {
    SDNES_CARTRIDGE_OK,
    SDNES_CARTRIDGE_INVALID,
    SDNES_CARTRIDGE_UNSUPPORTED,
    SDNES_CARTRIDGE_NO_MEMORY
} SdnesCartridgeResult;

/* On failure *cartridge is NULL. On success it owns a copy of the ROM. */
SdnesCartridgeResult sdnes_cartridge_load(const void *image, size_t size,
                                         SdnesCartridge **cartridge);
void sdnes_cartridge_free(SdnesCartridge *cartridge);

/* The board decodes the relevant CPU/PPU address region before calling these. */
uint8_t sdnes_cartridge_read_prg(const SdnesCartridge *cartridge, uint16_t address);
uint8_t sdnes_cartridge_read_chr(const SdnesCartridge *cartridge, uint16_t address);
uint16_t sdnes_cartridge_map_nametable(const SdnesCartridge *cartridge, uint16_t address);

#endif
