#include "mmc1.h"

void sdnes_mmc1_power(SdnesMmc1 *mapper)
{
    *mapper = (SdnesMmc1){.control = 0x0c, .last_write = UINT64_MAX};
}

static void write_register(SdnesMmc1 *mapper, uint16_t address, uint8_t data, uint64_t edge)
{
    bool consecutive = mapper->last_write != UINT64_MAX && edge - mapper->last_write == 24;
    mapper->last_write = edge;
    /* D7 resets the serial port even when the next-cycle inhibit masks D0. */
    if ((data & 0x80u) != 0) {
        mapper->shift = 0;
        mapper->shifted_bits = 0;
        mapper->control |= 0x0cu;
        return;
    }
    if (consecutive)
        return;
    mapper->shift |= (uint8_t)((data & 1u) << mapper->shifted_bits);
    if (++mapper->shifted_bits != 5)
        return;

    /* The fifth accepted write's address selects the destination. */
    switch ((address >> 13) & 3u) {
    case 0: mapper->control = mapper->shift; break;
    case 1: mapper->chr_bank_0 = mapper->shift; break;
    case 2: mapper->chr_bank_1 = mapper->shift; break;
    case 3: mapper->prg_bank = mapper->shift; break;
    }
    mapper->shift = 0;
    mapper->shifted_bits = 0;
}

static size_t prg_offset(const SdnesMmc1 *mapper, const SdnesCartridge *cartridge, uint16_t address)
{
    if (sdnes_cartridge_board(cartridge) == SDNES_MMC1_SEROM)
        return address & 0x7fffu;
    size_t size = sdnes_cartridge_prg_size(cartridge);
    size_t bank = mapper->prg_bank & 0x0fu;
    bool upper = (address & 0x4000u) != 0;
    switch ((mapper->control >> 2) & 3u) {
    case 0:
    case 1: bank = (bank & ~(size_t)1) | (upper ? 1u : 0u); break;
    case 2: bank = upper ? bank : 0; break;
    case 3: bank = upper ? (size >> 14) - 1u : bank; break;
    }
    return ((bank << 14) | (address & 0x3fffu)) & (size - 1u);
}

bool sdnes_mmc1_cpu(SdnesMmc1 *mapper, const SdnesCartridge *cartridge,
                   uint16_t address, bool m2, bool read, uint64_t edge,
                   SdnesBusSample previous, int *drive)
{
    bool ram = address >= 0x6000u && address < 0x8000u &&
               sdnes_cartridge_board(cartridge) == SDNES_MMC1_SKROM && (mapper->prg_bank & 0x10u) == 0;
    bool writing = m2 && !read && (address >= 0x8000u || ram);
    /* M2 closes the write using the previously resolved data bus. */
    if (!writing && mapper->write_open) {
        uint16_t closing = mapper->write_address;
        mapper->write_open = false;
        if (closing >= 0x8000u) {
            if ((previous.known & 0x81u) != 0x81u)
                return false;
            write_register(mapper, closing, previous.value, edge);
        } else {
            if (previous.known != UINT8_MAX)
                return false;
            mapper->ram[closing & 0x1fffu] = previous.value;
        }
    }
    if (writing) {
        mapper->write_open = true;
        mapper->write_address = address;
    }
    if (m2 && read) {
        if (address >= 0x8000u)
            *drive = sdnes_cartridge_prg_byte(cartridge, prg_offset(mapper, cartridge, address));
        else if (ram)
            *drive = mapper->ram[address & 0x1fffu];
    }
    return true;
}

uint8_t sdnes_mmc1_chr(const SdnesMmc1 *mapper, const SdnesCartridge *cartridge, uint16_t address)
{
    bool upper = (address & 0x1000u) != 0;
    unsigned int bank = mapper->chr_bank_0;
    if ((mapper->control & 0x10u) == 0)
        bank = (bank & ~1u) | (upper ? 1u : 0u);
    else if (upper)
        bank = mapper->chr_bank_1;
    size_t offset = ((size_t)bank << 12) | (address & 0x0fffu);
    return sdnes_cartridge_chr_byte(cartridge, offset & (sdnes_cartridge_chr_size(cartridge) - 1u));
}

uint16_t sdnes_mmc1_nametable(const SdnesMmc1 *mapper, uint16_t address)
{
    unsigned int page = 0;
    switch (mapper->control & 3u) {
    case 0: break;
    case 1: page = 0x400u; break;
    case 2: page = address & 0x400u; break;
    case 3: page = (address >> 1) & 0x400u; break;
    }
    return (uint16_t)((address & 0x3ffu) | page);
}
