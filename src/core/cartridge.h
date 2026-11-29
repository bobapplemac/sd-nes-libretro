#ifndef SDNES_CARTRIDGE_H
#define SDNES_CARTRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SdnesCartridge SdnesCartridge;

typedef enum {
    SDNES_NROM,
    SDNES_MMC1_SEROM,
    SDNES_MMC1_SLROM,
    SDNES_MMC1_SKROM,
    SDNES_MMC3_TLROM,
    SDNES_MMC3_TSROM,
    SDNES_MMC3_TKROM,
    SDNES_MMC3_TGROM
} SdnesCartridgeBoard;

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
SdnesCartridgeBoard sdnes_cartridge_board(const SdnesCartridge *cartridge);
bool sdnes_cartridge_is_mmc3(SdnesCartridgeBoard board);
bool sdnes_cartridge_mmc3_has_prg_ram(SdnesCartridgeBoard board);
bool sdnes_cartridge_alternate_irq(const SdnesCartridge *cartridge);
bool sdnes_cartridge_vertical_mirroring(const SdnesCartridge *cartridge);
size_t sdnes_cartridge_prg_size(const SdnesCartridge *cartridge);
size_t sdnes_cartridge_chr_size(const SdnesCartridge *cartridge);
uint8_t sdnes_cartridge_prg_byte(const SdnesCartridge *cartridge, size_t offset);
uint8_t sdnes_cartridge_chr_byte(const SdnesCartridge *cartridge, size_t offset);

/* The board decodes the relevant CPU/PPU address region before calling these. */
uint8_t sdnes_cartridge_read_prg(const SdnesCartridge *cartridge, uint16_t address);
uint8_t sdnes_cartridge_read_chr(const SdnesCartridge *cartridge, uint16_t address);
uint16_t sdnes_cartridge_map_nametable(const SdnesCartridge *cartridge, uint16_t address);

#endif
