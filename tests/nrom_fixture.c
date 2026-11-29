#include "nrom_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HEADER_SIZE = 16, PRG_BANK_SIZE = 16384, CHR_SIZE = 8192 };

static void make_nrom(uint8_t *image, const char *workload)
{
    static const uint8_t header[] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    static const uint8_t startup[] = {
        0x78,                         /* SEI */
        0xa9, 0, 0x8d, 0x00, 0x20,   /* Disable NMI and rendering. */
        0x8d, 0x01, 0x20,
        0x2c, 0x02, 0x20, 0x10, 0xfb, /* Wait for two vblanks. */
        0x2c, 0x02, 0x20, 0x10, 0xfb,
        0xa9, 0x3f, 0x8d, 0x06, 0x20, 0xa9, 0, 0x8d, 0x06, 0x20,
        0xa9, 0x0f, 0x8d, 0x07, 0x20, 0xa9, 0x21, 0x8d, 0x07, 0x20,
        0xa9, 0, 0x8d, 0x05, 0x20, 0x8d, 0x05, 0x20,
        0xa9, 1, 0x8d, 0x15, 0x40,   /* Enable continuous pulse audio. */
        0xa9, 0xbf, 0x8d, 0x00, 0x40, 0xa9, 0xfd, 0x8d, 0x02, 0x40,
        0xa9, 0xf8, 0x8d, 0x03, 0x40,
        0xa9, 0x1e, 0x8d, 0x01, 0x20  /* Enable rendering. */
    };
    uint8_t *prg = image + HEADER_SIZE;
    uint8_t *chr = prg + PRG_BANK_SIZE;
    memcpy(image, header, sizeof header);
    memcpy(prg, startup, sizeof startup);
    prg[0x3ffd] = 0x80;
    for (unsigned int row = 0; row < 8; ++row)
        chr[row] = (row & 1u) == 0 ? 0xaa : 0x55;

    uint8_t *loop = prg + sizeof startup;
    if (strcmp(workload, "transfers") == 0) {
        const uint8_t transfers[] = {
            0xa9, 0x80, 0x8d, 0x00, 0x20,   /* Enable vblank NMI. */
            0xa9, 0x0f, 0x8d, 0x10, 0x40,   /* Schedule a DMC fetch. */
            0xa9, 0x00, 0x8d, 0x12, 0x40, 0x8d, 0x13, 0x40,
            0xa9, 0x11, 0x8d, 0x15, 0x40,
            0xa9, 0x02, 0x8d, 0x14, 0x40,   /* OAM DMA from WRAM. */
            0xa9, 0x07, 0x8d, 0x16, 0x40,   /* Exercise all outputs and latch the controllers. */
            0xa9, 0x00, 0x8d, 0x16, 0x40,
            0xa2, 0x08,                     /* Read one full serial packet into WRAM. */
            0xad, 0x16, 0x40, 0x95, 0x00, 0xca, 0xd0, 0xf8,
            0x4c, sizeof startup + 5u, 0x80
        };
        static const uint8_t nmi_handler[] = {0xe6, 0x10, 0x40}; /* INC $10; RTI */
        memcpy(loop, transfers, sizeof transfers);
        memcpy(prg + 0x0100, nmi_handler, sizeof nmi_handler);
        prg[0x3ffb] = 0x81;
    } else if (strcmp(workload, "rendering-read") == 0) {
        const uint8_t reads[] = {
            0xad, 0x07, 0x20,             /* Read PPUDATA during rendering. */
            0x95, 0x00, 0xe8,             /* Store successive samples in WRAM. */
            0x4c, sizeof startup, 0x80
        };
        memcpy(loop, reads, sizeof reads);
    } else if (strcmp(workload, "poll-controller") == 0) {
        const uint8_t reads[] = {
            0xa9, 1, 0x8d, 0x16, 0x40, 0xa9, 0, 0x8d, 0x16, 0x40,
            0xa2, 8, 0xad, 0x16, 0x40, 0x4a, 0x26, 0x80, 0xca, 0xd0, 0xf7,
            0xa5, 0x80, 0x05, 0x81, 0x85, 0x81,
            0x4c, sizeof startup, 0x80
        };
        memcpy(loop, reads, sizeof reads);
    } else {
        loop[0] = 0x4c;
        loop[1] = sizeof startup;
        loop[2] = 0x80;
    }
}

SdnesCartridgeResult sdnes_fixture_load(const char *workload, SdnesCartridge **cartridge)
{
    static const size_t nrom128_size = HEADER_SIZE + PRG_BANK_SIZE + CHR_SIZE;
    if (strcmp(workload, "render") == 0 || strcmp(workload, "transfers") == 0 ||
        strcmp(workload, "rendering-read") == 0 || strcmp(workload, "poll-controller") == 0) {
        uint8_t image[HEADER_SIZE + PRG_BANK_SIZE + CHR_SIZE] = {0};
        make_nrom(image, workload);
        return sdnes_cartridge_load(image, nrom128_size, cartridge);
    }

    *cartridge = NULL;
    FILE *file = fopen(workload, "rb");
    if (file == NULL)
        return SDNES_CARTRIDGE_INVALID;
    const size_t limit = 8 * 1024 * 1024;
    uint8_t *image = malloc(limit + 1u);
    if (image == NULL) {
        fclose(file);
        return SDNES_CARTRIDGE_NO_MEMORY;
    }
    size_t size = fread(image, 1, limit + 1u, file);
    bool failed = ferror(file) != 0;
    SdnesCartridgeResult result = SDNES_CARTRIDGE_INVALID;
    if (fclose(file) == 0 && !failed && size <= limit)
        result = sdnes_cartridge_load(image, size, cartridge);
    free(image);
    return result;
}
