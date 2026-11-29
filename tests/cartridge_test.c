#include "cartridge.h"
#include "mmc1.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HEADER = 16, PRG = 16384, CHR = 8192 };

static void check(bool pass, const char *description)
{
    if (!pass) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static void check_error(const void *image, size_t size, SdnesCartridgeResult expected)
{
    SdnesCartridge *cartridge = NULL;
    SdnesCartridgeResult result = sdnes_cartridge_load(image, size, &cartridge);
    if (result != expected)
        fprintf(stderr, "Expected load result %d, got %d for size %zu\n",
                (int)expected, (int)result, size);
    check(result == expected && cartridge == NULL, "Failed loads must publish no cartridge");
}

static void check_mapping(unsigned int banks, bool vertical, bool nes20)
{
    size_t size = HEADER + banks * PRG + CHR;
    uint8_t *image = calloc(size, 1);
    check(image != NULL, "Allocate fixture");
    memcpy(image, "NES\x1a", 4);
    image[4] = (uint8_t)banks;
    image[5] = 1;
    image[6] = vertical ? 1u : 0u;
    image[7] = nes20 ? 8u : 0u;
    image[15] = nes20 ? 1u : 0u;
    image[HEADER + PRG - 1] = 0x49;
    image[HEADER + banks * PRG - 1] = banks == 1u ? 0x49 : 0xa1;
    image[size - 1] = 0x77;

    SdnesCartridge *cartridge = NULL;
    check(sdnes_cartridge_load(image, size, &cartridge) == SDNES_CARTRIDGE_OK,
          "Load qualified geometry");
    free(image);
    check(sdnes_cartridge_read_prg(cartridge, 0xbfff) == 0x49,
          "Read copied lower PRG bank");
    check(sdnes_cartridge_read_prg(cartridge, 0xffff) == (banks == 1u ? 0x49 : 0xa1),
          "Read mirrored or distinct upper PRG bank");
    check(sdnes_cartridge_read_chr(cartridge, 0x1fff) == 0x77, "Read copied CHR");

    for (unsigned int page = 0; page < 4; ++page) {
        uint16_t address = (uint16_t)(0x212bu + page * 0x400u);
        unsigned int ciram_page = vertical ? page % 2u : page / 2u;
        check(sdnes_cartridge_map_nametable(cartridge, address) == 0x12bu + ciram_page * 0x400u,
              "CIRAM A10 must follow the selected hardwired address line");
    }
    sdnes_cartridge_free(cartridge);
}

static void serial_register(SdnesMmc1 *mapper, const SdnesCartridge *cartridge,
                            uint16_t address, uint8_t value, uint64_t *edge)
{
    for (unsigned int bit = 0; bit < 5; ++bit) {
        int drive = SDNES_BUS_RELEASED;
        SdnesBusSample bus = {.known = UINT8_MAX, .value = (uint8_t)((value >> bit) & 1u)};
        *edge += 48;
        check(sdnes_mmc1_cpu(mapper, cartridge, address, true, false, *edge, bus, &drive) &&
              drive == SDNES_BUS_RELEASED, "Mapper register write has no ROM contention");
        check(sdnes_mmc1_cpu(mapper, cartridge, address, false, false, *edge + 12u, bus, &drive),
              "Mapper register write closes on M2");
    }
}

static void check_mmc1(void)
{
    enum { SEROM_PRG = 32768, SEROM_CHR = 16384, SIZE = HEADER + SEROM_PRG + SEROM_CHR };
    uint8_t *image = calloc(SIZE, 1);
    check(image != NULL, "Allocate an MMC1 test image");
    memcpy(image, "NES\x1a", 4);
    image[4] = 2;
    image[5] = 2;
    image[6] = 0x10;
    check_error(image, SIZE, SDNES_CARTRIDGE_UNSUPPORTED);
    image[7] = 8;
    check_error(image, SIZE, SDNES_CARTRIDGE_UNSUPPORTED);
    image[8] = 0x50;
    check_error(image, SIZE - 1, SDNES_CARTRIDGE_INVALID);
    for (unsigned int bank = 0; bank < 4; ++bank)
        image[HEADER + SEROM_PRG + 4096u * bank] = (uint8_t)bank;
    image[HEADER + 16384] = 0xa4;
    SdnesCartridge *cartridge = NULL;
    check(sdnes_cartridge_load(image, SIZE, &cartridge) == SDNES_CARTRIDGE_OK,
          "Load the explicit fixed PRG board");
    free(image);

    SdnesMmc1 mapper;
    sdnes_mmc1_power(&mapper);
    uint64_t edge = 0;
    serial_register(&mapper, cartridge, 0x8000, 0x12, &edge);
    serial_register(&mapper, cartridge, 0xa000, 3, &edge);
    serial_register(&mapper, cartridge, 0xc000, 2, &edge);
    serial_register(&mapper, cartridge, 0xe000, 7, &edge);
    int drive = SDNES_BUS_RELEASED;
    check(sdnes_mmc1_cpu(&mapper, cartridge, 0xc000, true, true, edge + 48u,
                        (SdnesBusSample){0}, &drive) && drive == 0xa4,
          "SEROM upper PRG stays fixed regardless of the registers");
    check(sdnes_mmc1_chr(&mapper, cartridge, 0) == 3 &&
          sdnes_mmc1_chr(&mapper, cartridge, 0x1000) == 2, "Independent 4 KiB CHR banks");
    check(sdnes_mmc1_nametable(&mapper, 0x2400) == 0x400 &&
          sdnes_mmc1_nametable(&mapper, 0x2800) == 0, "Vertical mirroring");
    serial_register(&mapper, cartridge, 0x8000, 3, &edge);
    check(sdnes_mmc1_chr(&mapper, cartridge, 0) == 2 &&
          sdnes_mmc1_chr(&mapper, cartridge, 0x1000) == 3, "Aligned 8 KiB CHR bank");
    check(sdnes_mmc1_nametable(&mapper, 0x2400) == 0 &&
          sdnes_mmc1_nametable(&mapper, 0x2800) == 0x400, "Horizontal mirroring");
    serial_register(&mapper, cartridge, 0x8000, 1, &edge);
    check(sdnes_mmc1_nametable(&mapper, 0x2000) == 0x400, "Upper single screen");
    serial_register(&mapper, cartridge, 0x8000, 0, &edge);
    check(sdnes_mmc1_nametable(&mapper, 0x2c00) == 0, "Lower single screen");
    sdnes_cartridge_free(cartridge);
}

static void check_mmc3_headers(void)
{
    enum { CHR_RAM_IMAGE = HEADER + 131072 };
    uint8_t *image = calloc(CHR_RAM_IMAGE, 1);
    check(image != NULL, "Allocate an MMC3 CHR RAM image");
    memcpy(image, "NES\x1a", 4);
    image[4] = 8;
    image[6] = 0x40;
    check_error(image, CHR_RAM_IMAGE, SDNES_CARTRIDGE_UNSUPPORTED);
    image[7] = 8;
    check_error(image, CHR_RAM_IMAGE, SDNES_CARTRIDGE_UNSUPPORTED);
    image[11] = 9;
    check_error(image, CHR_RAM_IMAGE, SDNES_CARTRIDGE_UNSUPPORTED);
    image[11] = 7;
    image[8] = 0x10;
    check_error(image, CHR_RAM_IMAGE, SDNES_CARTRIDGE_UNSUPPORTED);
    image[8] = 0x40;
    check_error(image, CHR_RAM_IMAGE - 1u, SDNES_CARTRIDGE_INVALID);
    SdnesCartridge *cartridge = NULL;
    check(sdnes_cartridge_load(image, CHR_RAM_IMAGE, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_cartridge_board(cartridge) == SDNES_MMC3_TGROM &&
          sdnes_cartridge_alternate_irq(cartridge), "Explicit MMC3 alternate IRQ with TGROM CHR RAM");
    sdnes_cartridge_free(cartridge);
    free(image);
}

int main(void)
{
    for (unsigned int banks = 1; banks <= 2; ++banks) {
        check_mapping(banks, false, false);
        check_mapping(banks, true, false);
        check_mapping(banks, false, true);
        check_mapping(banks, true, true);
    }

    static uint8_t image[HEADER + PRG + CHR + 1] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    const size_t size = sizeof image - 1u;
    check_error(NULL, size, SDNES_CARTRIDGE_INVALID);
    check_error(image, HEADER - 1u, SDNES_CARTRIDGE_INVALID);
    check_error(image, HEADER + PRG - 1u, SDNES_CARTRIDGE_INVALID);
    check_error(image, size - 1u, SDNES_CARTRIDGE_INVALID);
    check_error(image, size + 1u, SDNES_CARTRIDGE_INVALID);
    image[6] = 0x02;
    check_error(image, size, SDNES_CARTRIDGE_UNSUPPORTED);
    image[6] = 0x10;
    check_error(image, size, SDNES_CARTRIDGE_UNSUPPORTED);
    image[6] = 0;
    image[7] = 0x08;
    image[9] = 0xff;
    image[4] = 0xff;
    check_error(image, size, SDNES_CARTRIDGE_INVALID);
    image[4] = 14 * 4;
    image[5] = 13 * 4;
    SdnesCartridge *cartridge = NULL;
    check(sdnes_cartridge_load(image, size, &cartridge) == SDNES_CARTRIDGE_OK,
          "Load valid NES 2.0 exponent sizes");
    sdnes_cartridge_free(cartridge);
    sdnes_cartridge_free(NULL);
    check_mmc1();
    check_mmc3_headers();
    return EXIT_SUCCESS;
}
