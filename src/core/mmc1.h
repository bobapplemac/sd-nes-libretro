#ifndef SDNES_MMC1_H
#define SDNES_MMC1_H

#include "cartridge.h"
#include "bus.h"

enum { SDNES_MMC1_RAM_SIZE = 8 * 1024 };

typedef struct {
    uint64_t last_write;
    uint16_t write_address;
    bool write_open;
    uint8_t shift;
    unsigned int shifted_bits;
    uint8_t control;
    uint8_t chr_bank_0;
    uint8_t chr_bank_1;
    uint8_t prg_bank;
    uint8_t ram[SDNES_MMC1_RAM_SIZE];
} SdnesMmc1;

void sdnes_mmc1_power(SdnesMmc1 *mapper);
bool sdnes_mmc1_cpu(SdnesMmc1 *mapper, const SdnesCartridge *cartridge,
                   uint16_t address, bool m2, bool read, uint64_t edge,
                   SdnesBusSample previous, int *drive);
uint8_t sdnes_mmc1_chr(const SdnesMmc1 *mapper, const SdnesCartridge *cartridge, uint16_t address);
uint16_t sdnes_mmc1_nametable(const SdnesMmc1 *mapper, uint16_t address);

#endif
