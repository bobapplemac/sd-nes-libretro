#ifndef SDNES_MMC3_H
#define SDNES_MMC3_H

#include "cartridge.h"
#include "bus.h"

enum { SDNES_MMC3_RAM_SIZE = 8 * 1024 };

typedef struct {
    uint8_t banks[8];
    uint8_t bank_select;
    uint8_t ram_protect;
    bool horizontal;

    uint8_t irq_latch;
    uint8_t irq_counter;
    bool irq_reload;
    bool irq_enabled;
    bool irq_asserted;
    bool alternate_irq;
    bool a12;
    unsigned int low_m2_edges;

    bool previous_m2;
    bool cpu_read_driving;
    bool cpu_write_open;
    uint16_t cpu_write_address;
    bool chr_write_open;
    uint16_t chr_write_offset;
    /* TGROM has CHR RAM. TSROM and TKROM instead have PRG RAM. */
    uint8_t ram[SDNES_MMC3_RAM_SIZE];
} SdnesMmc3;

void sdnes_mmc3_power(SdnesMmc3 *mapper, const SdnesCartridge *cartridge);
void sdnes_mmc3_set_ppu_address(SdnesMmc3 *mapper, uint16_t upper_address);
uint16_t sdnes_mmc3_nametable(const SdnesMmc3 *mapper, uint16_t address);
bool sdnes_mmc3_cpu(SdnesMmc3 *mapper, const SdnesCartridge *cartridge, uint16_t address,
                   bool m2, bool read, SdnesBusSample previous, int *drive);
bool sdnes_mmc3_chr(SdnesMmc3 *mapper, const SdnesCartridge *cartridge, uint16_t address,
                   bool selected, bool read, bool write, SdnesBusSample previous, int *drive);

#endif
