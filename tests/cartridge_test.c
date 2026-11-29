#include "cartridge.h"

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
    return EXIT_SUCCESS;
}
