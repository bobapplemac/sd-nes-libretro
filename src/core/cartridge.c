#include "cartridge.h"

#include <stdlib.h>
#include <string.h>

enum {
    HEADER_SIZE = 16,
    PRG_BANK_SIZE = 16 * 1024,
    CHR_ROM_SIZE = 8 * 1024
};

struct SdnesCartridge {
    size_t prg_size;
    size_t chr_size;
    SdnesCartridgeBoard board;
    bool vertical_mirroring;
    bool alternate_irq;
    uint8_t rom[];
};

static SdnesCartridgeResult validate_nes20(const uint8_t *header)
{
    if ((header[12] & 0xfcu) != 0 || header[13] != 0 ||
        (header[14] & 0xfcu) != 0 || (header[15] & 0x80u) != 0)
        return SDNES_CARTRIDGE_INVALID;

    if ((header[12] != 0 && header[12] != 2) ||
        header[14] != 0 || header[15] > 1)
        return SDNES_CARTRIDGE_UNSUPPORTED;

    return SDNES_CARTRIDGE_OK;
}

static SdnesCartridgeResult validate_ines(const uint8_t *header)
{
    for (size_t index = 10; index < HEADER_SIZE; ++index) {
        if (header[index] != 0)
            return SDNES_CARTRIDGE_UNSUPPORTED;
    }
    if (header[8] != 0)
        return SDNES_CARTRIDGE_UNSUPPORTED;
    if ((header[9] & 0xfeu) != 0)
        return SDNES_CARTRIDGE_INVALID;
    if (header[9] != 0)
        return SDNES_CARTRIDGE_UNSUPPORTED;

    return SDNES_CARTRIDGE_OK;
}

static bool read_rom_size(uint8_t low, unsigned int high, size_t bank_size,
                          size_t *size)
{
    if (high != 0x0fu) {
        *size = ((size_t)high * 256u + low) * bank_size;
        return true;
    }

    /* NES 2.0 exponent notation represents a byte count. Keep the reference's
       signed 32-bit size limit before shifting, even on a 64-bit host. */
    unsigned int exponent = low >> 2;
    uint32_t multiplier = (low & 3u) * 2u + 1u;
    if (exponent >= 31u || multiplier > ((uint32_t)INT32_MAX >> exponent))
        return false;
    *size = (size_t)(multiplier << exponent);
    return true;
}

static bool classify_mmc3(const uint8_t *header, size_t prg_size, size_t chr_size,
                          SdnesCartridgeBoard *board)
{
    unsigned int submapper = header[8] >> 4;
    if ((submapper != 0 && submapper != 4) ||
        (prg_size != 131072u && prg_size != 262144u && prg_size != 524288u))
        return false;

    bool battery = (header[6] & 2u) != 0;
    if (chr_size == 0 && header[11] == 0x07u && !battery && header[10] == 0) {
        *board = SDNES_MMC3_TGROM;
        return true;
    }

    if (chr_size < 8192u || chr_size > 262144u || (chr_size & (chr_size - 1u)) != 0 || header[11] != 0)
        return false;
    if (!battery && header[10] == 0)
        *board = SDNES_MMC3_TLROM;
    else if (!battery && header[10] == 0x07u)
        *board = SDNES_MMC3_TSROM;
    else if (battery && header[10] == 0x70u)
        *board = SDNES_MMC3_TKROM;
    else
        return false;
    return true;
}

SdnesCartridgeResult sdnes_cartridge_load(const void *image, size_t size,
                                         SdnesCartridge **cartridge)
{
    static const uint8_t magic[] = {0x4e, 0x45, 0x53, 0x1a};
    if (cartridge == NULL)
        return SDNES_CARTRIDGE_INVALID;
    *cartridge = NULL;
    if (image == NULL || size < HEADER_SIZE || memcmp(image, magic, sizeof magic) != 0)
        return SDNES_CARTRIDGE_INVALID;

    const uint8_t *header = image;
    unsigned int format = header[7] & 0x0cu;
    bool nes20 = format == 0x08u;
    unsigned int mapper = (header[6] >> 4) | (header[7] & 0xf0u);
    if (nes20)
        mapper |= (header[8] & 0x0fu) << 8;
    if ((!nes20 && format != 0) || (header[6] & 0x0cu) != 0 ||
        (header[7] & 3u) != 0 || (mapper != 0 && (!nes20 || (mapper != 1 && mapper != 4))))
        return SDNES_CARTRIDGE_UNSUPPORTED;
    if (mapper == 0 && ((header[6] & 2u) != 0 ||
        (nes20 && (header[8] != 0 || header[10] != 0 || header[11] != 0))))
        return SDNES_CARTRIDGE_UNSUPPORTED;

    SdnesCartridgeResult result = nes20 ? validate_nes20(header) : validate_ines(header);
    if (result != SDNES_CARTRIDGE_OK)
        return result;

    size_t prg_size;
    size_t chr_size;
    if (!read_rom_size(header[4], nes20 ? header[9] & 0x0fu : 0u, PRG_BANK_SIZE, &prg_size) ||
        !read_rom_size(header[5], nes20 ? (unsigned int)header[9] >> 4 : 0u, CHR_ROM_SIZE, &chr_size))
        return SDNES_CARTRIDGE_INVALID;
    SdnesCartridgeBoard board = SDNES_NROM;
    if (mapper == 0) {
        if ((prg_size != PRG_BANK_SIZE && prg_size != 2u * PRG_BANK_SIZE) ||
            chr_size != CHR_ROM_SIZE)
            return SDNES_CARTRIDGE_UNSUPPORTED;
    } else if (mapper == 4) {
        if (!classify_mmc3(header, prg_size, chr_size, &board))
            return SDNES_CARTRIDGE_UNSUPPORTED;
    } else {
        unsigned int submapper = header[8] >> 4;
        bool battery = (header[6] & 2u) != 0;
        bool banked = submapper == 0 && (prg_size == 131072u || prg_size == 262144u) &&
                      chr_size >= 8192u && chr_size <= 131072u && (chr_size & (chr_size - 1u)) == 0;
        if (header[11] != 0)
            return SDNES_CARTRIDGE_UNSUPPORTED;
        if (submapper == 5 && prg_size == 32768u && chr_size == 16384u && !battery && header[10] == 0)
            board = SDNES_MMC1_SEROM;
        else if (banked && !battery && header[10] == 0)
            board = SDNES_MMC1_SLROM;
        else if (banked && battery && header[10] == 0x70u)
            board = SDNES_MMC1_SKROM;
        else
            return SDNES_CARTRIDGE_UNSUPPORTED;
    }
    if (size != HEADER_SIZE + prg_size + chr_size)
        return SDNES_CARTRIDGE_INVALID;

    SdnesCartridge *loaded = malloc(sizeof *loaded + prg_size + chr_size);
    if (loaded == NULL)
        return SDNES_CARTRIDGE_NO_MEMORY;
    loaded->prg_size = prg_size;
    loaded->chr_size = chr_size;
    loaded->board = board;
    loaded->vertical_mirroring = (header[6] & 1u) != 0;
    loaded->alternate_irq = mapper == 4 && (header[8] >> 4) == 4;
    memcpy(loaded->rom, header + HEADER_SIZE, prg_size + chr_size);
    *cartridge = loaded;
    return SDNES_CARTRIDGE_OK;
}

void sdnes_cartridge_free(SdnesCartridge *cartridge)
{
    free(cartridge);
}

SdnesCartridgeBoard sdnes_cartridge_board(const SdnesCartridge *cartridge)
{
    return cartridge->board;
}

bool sdnes_cartridge_is_mmc3(SdnesCartridgeBoard board)
{
    return board >= SDNES_MMC3_TLROM && board <= SDNES_MMC3_TGROM;
}

bool sdnes_cartridge_mmc3_has_prg_ram(SdnesCartridgeBoard board)
{
    return board == SDNES_MMC3_TSROM || board == SDNES_MMC3_TKROM;
}

bool sdnes_cartridge_alternate_irq(const SdnesCartridge *cartridge)
{
    return cartridge->alternate_irq;
}

bool sdnes_cartridge_vertical_mirroring(const SdnesCartridge *cartridge)
{
    return cartridge->vertical_mirroring;
}

size_t sdnes_cartridge_prg_size(const SdnesCartridge *cartridge)
{
    return cartridge->prg_size;
}

size_t sdnes_cartridge_chr_size(const SdnesCartridge *cartridge)
{
    return cartridge->chr_size;
}

uint8_t sdnes_cartridge_prg_byte(const SdnesCartridge *cartridge, size_t offset)
{
    return cartridge->rom[offset];
}

uint8_t sdnes_cartridge_chr_byte(const SdnesCartridge *cartridge, size_t offset)
{
    return cartridge->rom[cartridge->prg_size + offset];
}

uint8_t sdnes_cartridge_read_prg(const SdnesCartridge *cartridge, uint16_t address)
{
    /* NROM-128 repeats the lower 16 KiB at $C000. */
    return cartridge->rom[address & (cartridge->prg_size - 1u)];
}

uint8_t sdnes_cartridge_read_chr(const SdnesCartridge *cartridge, uint16_t address)
{
    return cartridge->rom[cartridge->prg_size + (address & (CHR_ROM_SIZE - 1u))];
}

uint16_t sdnes_cartridge_map_nametable(const SdnesCartridge *cartridge, uint16_t address)
{
    /* Hardwired CIRAM A10 receives PPU A10 for vertical, A11 for horizontal. */
    unsigned int page_shift = cartridge->vertical_mirroring ? 0u : 1u;
    return (uint16_t)((address & 0x03ffu) | ((address >> page_shift) & 0x0400u));
}
