#include "mmc3.h"

void sdnes_mmc3_power(SdnesMmc3 *mapper, const SdnesCartridge *cartridge)
{
    *mapper = (SdnesMmc3){
        .horizontal = !sdnes_cartridge_vertical_mirroring(cartridge),
        .alternate_irq = sdnes_cartridge_alternate_irq(cartridge)
    };
}

static void write_register(SdnesMmc3 *mapper, uint16_t address, uint8_t value)
{
    switch (address & 0xe001u) {
    case 0x8000: mapper->bank_select = value; break;
    case 0x8001: mapper->banks[mapper->bank_select & 7u] = value; break;
    case 0xa000: mapper->horizontal = (value & 1u) != 0; break;
    case 0xa001: mapper->ram_protect = value; break;
    case 0xc000: mapper->irq_latch = value; break;
    case 0xc001:
        mapper->irq_counter = 0;
        mapper->irq_reload = true;
        break;
    case 0xe000:
        mapper->irq_enabled = false;
        mapper->irq_asserted = false;
        break;
    case 0xe001: mapper->irq_enabled = true; break;
    }
}

static void clock_irq(SdnesMmc3 *mapper)
{
    bool decrementing = mapper->irq_counter != 0 && !mapper->irq_reload;
    bool explicitly_reloaded = mapper->irq_reload;
    mapper->irq_counter = decrementing ? (uint8_t)(mapper->irq_counter - 1u) : mapper->irq_latch;
    mapper->irq_reload = false;
    if (mapper->irq_counter == 0 && mapper->irq_enabled &&
        (!mapper->alternate_irq || decrementing || explicitly_reloaded))
        mapper->irq_asserted = true;
}

void sdnes_mmc3_set_ppu_address(SdnesMmc3 *mapper, uint16_t upper_address)
{
    bool high = (upper_address & 0x1000u) != 0;
    if (high && !mapper->a12) {
        /* A12 must stay low across three real M2 falling edges. */
        if (mapper->low_m2_edges == 3)
            clock_irq(mapper);
        mapper->low_m2_edges = 0;
    }
    mapper->a12 = high;
}

static size_t prg_offset(const SdnesMmc3 *mapper, uint16_t address, size_t size)
{
    size_t last = (size >> 13) - 1u;
    unsigned int slot = (address >> 13) & 3u;
    if ((mapper->bank_select & 0x40u) != 0 && (slot & 1u) == 0)
        slot ^= 2u;
    size_t bank;
    switch (slot) {
    case 0: bank = mapper->banks[6] & 0x3fu; break;
    case 1: bank = mapper->banks[7] & 0x3fu; break;
    case 2: bank = last - 1u; break;
    default: bank = last; break;
    }
    return ((bank << 13) | (address & 0x1fffu)) & (size - 1u);
}

static size_t chr_offset(const SdnesMmc3 *mapper, uint16_t address, size_t size)
{
    unsigned int slot = ((address >> 10) & 7u) ^ ((mapper->bank_select & 0x80u) != 0 ? 4u : 0u);
    unsigned int bank = slot < 4 ? (mapper->banks[slot >> 1] & 0xfeu) | (slot & 1u) :
                                  mapper->banks[slot - 2u];
    return (((size_t)bank << 10) | (address & 0x3ffu)) & (size - 1u);
}

uint16_t sdnes_mmc3_nametable(const SdnesMmc3 *mapper, uint16_t address)
{
    unsigned int shift = mapper->horizontal ? 1u : 0u;
    return (uint16_t)((address & 0x3ffu) | ((address >> shift) & 0x400u));
}

bool sdnes_mmc3_cpu(SdnesMmc3 *mapper, const SdnesCartridge *cartridge, uint16_t address,
                   bool m2, bool read, SdnesBusSample previous, int *drive)
{
    /* If the PPU changes A12 at the same transition, the board publishes it
       after settling this M2 edge and closing any CPU write. */
    if (mapper->previous_m2 && !m2 && !mapper->a12 && mapper->low_m2_edges < 3)
        ++mapper->low_m2_edges;
    mapper->previous_m2 = m2;

    bool ram_selected = address >= 0x6000u && address < 0x8000u &&
        sdnes_cartridge_mmc3_has_prg_ram(sdnes_cartridge_board(cartridge)) &&
        (mapper->ram_protect & 0x80u) != 0;
    bool ram_writable = ram_selected && (mapper->ram_protect & 0x40u) == 0;
    bool writing = m2 && !read && (address >= 0x8000u || ram_writable);
    if (!writing && mapper->cpu_write_open) {
        uint16_t closing = mapper->cpu_write_address;
        mapper->cpu_write_open = false;
        if (previous.known != UINT8_MAX)
            return false;
        if (closing >= 0x8000u)
            write_register(mapper, closing, previous.value);
        else
            mapper->ram[closing & 0x1fffu] = previous.value;
    }
    if (writing) {
        mapper->cpu_write_open = true;
        mapper->cpu_write_address = address;
    }
    mapper->cpu_read_driving = m2 && read && (address >= 0x8000u || ram_selected);
    if (mapper->cpu_read_driving) {
        if (address >= 0x8000u)
            *drive = sdnes_cartridge_prg_byte(cartridge, prg_offset(mapper, address, sdnes_cartridge_prg_size(cartridge)));
        else
            *drive = mapper->ram[address & 0x1fffu];
    }
    return true;
}

bool sdnes_mmc3_chr(SdnesMmc3 *mapper, const SdnesCartridge *cartridge, uint16_t address,
                   bool selected, bool read, bool write, SdnesBusSample previous, int *drive)
{
    bool chr_ram = sdnes_cartridge_board(cartridge) == SDNES_MMC3_TGROM;
    size_t size = chr_ram ? SDNES_MMC3_RAM_SIZE : sdnes_cartridge_chr_size(cartridge);
    size_t offset = chr_offset(mapper, address, size);
    if (selected && write && chr_ram) {
        mapper->chr_write_open = true;
        mapper->chr_write_offset = (uint16_t)offset;
    } else if (mapper->chr_write_open) {
        mapper->chr_write_open = false;
        if (previous.known != UINT8_MAX)
            return false;
        mapper->ram[mapper->chr_write_offset] = previous.value;
    }
    if (selected && read)
        *drive = chr_ram ? mapper->ram[offset] : sdnes_cartridge_chr_byte(cartridge, offset);
    return true;
}
