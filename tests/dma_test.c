#include "board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(bool pass, const char *description)
{
    if (!pass) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static SdnesCpuTransfer close_cycle(SdnesRp2a03 *chip, uint8_t value)
{
    SdnesBusSample sample = {.value = value, .driven = 0xff, .known = 0xff};
    SdnesCpuTransfer transfer = sdnes_rp2a03_clock(chip, 24, true, true, true, sample, false);
    int drive;
    check(sdnes_rp2a03_publish_strobe(chip, true, &drive) && drive == SDNES_BUS_RELEASED,
          "CPU cycle boundary publishes new address and releases old write drive");
    return transfer;
}

static void read_core(SdnesRp2a03 *chip, uint16_t address, uint8_t byte)
{
    check(chip->bus_owner == RP2A03_CORE && chip->external_read &&
          chip->external_address == address, "Core read address");
    check(close_cycle(chip, byte) == RP2A03_EXTERNAL_TRANSFER, "External core read completed");
}

static void check_oam_dma(bool initial_get)
{
    SdnesRp2a03 chip;
    sdnes_rp2a03_power(&chip, initial_get);
    sdnes_rp2a03_apply_reset(&chip, true);
    sdnes_cpu_fetch_at(&chip.cpu, 0x8000);
    sdnes_rp2a03_publish_cycle(&chip, true);
    read_core(&chip, 0x8000, 0xa9); /* LDA #$02 */
    read_core(&chip, 0x8001, 0x02);
    read_core(&chip, 0x8002, 0x8d); /* STA $4014 */
    read_core(&chip, 0x8003, 0x14);
    read_core(&chip, 0x8004, 0x40);
    check(chip.external_address == 0x4014 && !chip.external_read,
          "CPU prepares the OAM page write");
    check(close_cycle(&chip, 0) == RP2A03_EXTERNAL_TRANSFER, "OAM page write completes");

    unsigned int held_reads = 0;
    unsigned int pairs = 0;
    for (unsigned int cycle = 0; chip.bus_owner != RP2A03_CORE; ++cycle) {
        check(cycle < 515, "DMA must finish after up to 514 cycles");
        check(chip.cpu.pc == 0x8005, "OAM DMA holds the pending core opcode");
        if (chip.bus_owner == RP2A03_HELD_CORE_READ) {
            check(pairs == 0 && chip.external_address == 0x8005,
                  "Initial halt and alignment reads leave CPU address on the bus");
            ++held_reads;
            close_cycle(&chip, 0xea);
        } else {
            check(chip.bus_owner == RP2A03_OAM_READ && chip.get_cycle &&
                  chip.external_address == 0x0200u + pairs, "OAM reads the source page on GET");
            uint8_t value = (uint8_t)(pairs ^ 0x96u);
            close_cycle(&chip, value);
            check(chip.bus_owner == RP2A03_OAM_WRITE && !chip.get_cycle &&
                  chip.external_address == 0x2004 && !chip.external_read,
                  "OAM writes the buffered byte to $2004 on PUT");

            int drive;
            SdnesBusSample unused = {0};
            check(sdnes_rp2a03_next_strobe(&chip) == 9, "M2 rise is first in the OAM PUT cycle");
            sdnes_rp2a03_clock(&chip, 9, true, true, true, unused, false);
            check(sdnes_rp2a03_m2_high(&chip, true) &&
                  sdnes_rp2a03_publish_strobe(&chip, true, &drive) && drive == SDNES_BUS_RELEASED,
                  "OAM write M2 rises three transitions before data drive");
            check(sdnes_rp2a03_next_strobe(&chip) == 3, "Write data drive scheduled at phase 12");
            sdnes_rp2a03_clock(&chip, 12, true, true, true, unused, false);
            check(sdnes_rp2a03_publish_strobe(&chip, true, &drive) && drive == value,
                  "OAM write drives the prior read byte");
            close_cycle(&chip, value);
            ++pairs;
        }
    }
    check(pairs == 256 && held_reads == (initial_get ? 2u : 1u) &&
          !chip.oam_buffer_full && !chip.oam_active && chip.external_address == 0x8005,
          "OAM DMA consumes 513 or 514 cycles and returns to the held read");
}

static void check_dmc_load(void)
{
    SdnesRp2a03 chip;
    sdnes_rp2a03_power(&chip, true);
    sdnes_rp2a03_apply_reset(&chip, true);
    sdnes_cpu_fetch_at(&chip.cpu, 0x8000);
    sdnes_rp2a03_publish_cycle(&chip, true);
    sdnes_apu_write(&chip.apu, 0x4010, 0x8f, true);
    sdnes_apu_write(&chip.apu, 0x4015, 0x10, true);
    for (unsigned int elapsed = 0; elapsed < 4; ++elapsed) {
        check(chip.bus_owner == RP2A03_CORE, "DMC load waits through first GET");
        close_cycle(&chip, 0xea);
    }
    check(chip.bus_owner == RP2A03_HELD_CORE_READ && chip.get_cycle &&
          chip.dmc_dummy_read_pending, "DMC load halts on the second GET");
    uint16_t held_pc = chip.cpu.pc;
    close_cycle(&chip, 0xea);
    check(chip.bus_owner == RP2A03_HELD_CORE_READ && !chip.get_cycle &&
          chip.dmc_sample_get_pending, "DMC dummy cycle prepares the sample GET");
    close_cycle(&chip, 0xea);
    check(chip.bus_owner == RP2A03_DMC_READ && chip.get_cycle && chip.external_address == 0xc000,
          "DMC fetch uses the reader address on GET");
    close_cycle(&chip, 0x6e);
    check(chip.cpu.pc == held_pc && chip.bus_owner == RP2A03_CORE &&
          chip.apu.dmc.buffer_full && chip.apu.dmc.sample_buffer == 0x6e &&
          chip.apu.dmc.interrupt_requested, "DMC fetch fills the buffer without advancing core state");
    close_cycle(&chip, 0xea);
    check(chip.cpu.pc == held_pc + 1u, "Next cycle advances the released core");
}

static void check_internal_status(void)
{
    SdnesRp2a03 chip;
    sdnes_rp2a03_power(&chip, true);
    sdnes_cpu_fetch_at(&chip.cpu, 0x8000);
    sdnes_rp2a03_publish_cycle(&chip, true);
    read_core(&chip, 0x8000, 0xad); /* LDA $4015 */
    read_core(&chip, 0x8001, 0x15);
    read_core(&chip, 0x8002, 0x40);
    check(chip.external_address == 0x4015, "CPU publishes the internal status address");
    chip.internal_data = 0x20;
    chip.apu.frame_interrupt_status = true;
    chip.apu.frame_interrupt_requested = true;
    SdnesBusSample undefined = {0};
    check(sdnes_rp2a03_clock(&chip, 24, true, true, true, undefined, false) == RP2A03_NO_TRANSFER &&
          chip.cpu.a == 0x60 && chip.internal_data == 0x20 &&
          !chip.apu.frame_interrupt_requested, "$4015 acknowledges using the internal data path");
    sdnes_rp2a03_publish_cycle(&chip, true);
    check(sdnes_rp2a03_clock(&chip, 24, true, true, true, undefined, false) == RP2A03_UNDEFINED_READ,
          "Undefined external read is reported before core or DMA advances");
}

static SdnesCartridge *start_board(SdnesBoard *board, const uint8_t *program, size_t length)
{
    enum { HEADER = 16, PRG = 16384, CHR = 8192 };
    uint8_t image[HEADER + PRG + CHR] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    uint8_t *prg = image + HEADER;
    memset(prg, 0xea, PRG);
    memcpy(prg, program, length);
    for (unsigned int byte = 0; byte < 256; ++byte)
        prg[0x200u + byte] = (uint8_t)(byte ^ 0x5au);
    prg[0x3ffc] = 0;
    prg[0x3ffd] = 0x80;
    SdnesCartridge *cartridge = NULL;
    check(sdnes_cartridge_load(image, sizeof image, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_board_power(board, cartridge, 0, true), "Power on the independent NROM DMA fixture");
    return cartridge;
}

static void step_board(SdnesBoard *board)
{
    check(sdnes_board_advance(board, 1), "The motherboard DMA fixture must settle without a bus fault");
}

static void find_bus_data(SdnesBoard *board, uint16_t address, bool read)
{
    for (unsigned int elapsed = 0; elapsed < 24000; ++elapsed) {
        step_board(board);
        if (board->cpu.cycle_phase == 12 &&
            board->cpu.external_address == address && board->cpu.external_read == read)
            return;
    }
    check(false, "CPU did not reach the selected DMA bus address");
}

static void close_board_cycle(SdnesBoard *board)
{
    do {
        step_board(board);
    } while (!board->cpu.cycle_boundary);
}

static void check_oam_page_rmw(void)
{
    static const uint8_t program[] = {0x0e, 0x14, 0x40, 0xea}; /* ASL $4014; NOP */
    SdnesBoard board;
    SdnesCartridge *cartridge = start_board(&board, program, sizeof program);
    find_bus_data(&board, 0x4014, false);
    check(board.cpu_data.sample.value == 0x40, "OAM DMA RMW starts with the retained address byte");
    close_board_cycle(&board);
    find_bus_data(&board, 0x4014, false);
    check(board.cpu_data.sample.value == 0x80, "Consecutive write replaces the OAM DMA page before a read halt");
    close_board_cycle(&board);
    find_bus_data(&board, 0x8000, true);
    check(board.cpu.bus_owner == RP2A03_OAM_READ && board.cpu.get_cycle &&
          board.cpu.cpu.bus_address == 0x8003, "OAM uses the second page and holds the next opcode");
    sdnes_cartridge_free(cartridge);
}

static SdnesCartridge *start_oam_fixture(SdnesBoard *board)
{
    static const uint8_t program[] = {0xa9, 0x82, 0x8d, 0x14, 0x40, 0xea}; /* LDA #$82; STA $4014; NOP */
    return start_board(board, program, sizeof program);
}

static void check_oam_dmc_retry(void)
{
    SdnesBoard board;
    SdnesCartridge *cartridge = start_oam_fixture(&board);
    find_bus_data(&board, 0x8208, true);
    sdnes_dmc_enable(&board.cpu.apu.dmc, true, board.cpu.get_cycle);
    unsigned int offset = 8;
    for (unsigned int cycle = 0; cycle < 12 && board.cpu.bus_owner != RP2A03_DMC_READ; ++cycle) {
        if (board.cpu.bus_owner == RP2A03_OAM_READ)
            ++offset;
        close_board_cycle(&board);
    }
    check(board.cpu.bus_owner == RP2A03_DMC_READ && board.cpu.external_address == 0xc000,
          "DMC steals a read from the concurrent OAM transfer");
    close_board_cycle(&board);
    check(board.cpu.external_read && board.cpu.external_address == board.cpu.cpu.bus_address,
          "The cycle after the DMC read exposes the held CPU address");
    close_board_cycle(&board);
    check(board.cpu.external_address == 0x8200u + offset && board.cpu.bus_owner == RP2A03_OAM_READ,
          "OAM retries the displaced source address");
    for (unsigned int cycle = 0; cycle < 512 && board.cpu.external_address != 0x8006; ++cycle)
        close_board_cycle(&board);
    check(board.cpu.external_address == 0x8006, "CPU resumes after the complete OAM transfer");
    for (unsigned int i = 0; i < 256; ++i)
        check(board.ppu.primary_oam[i] == ((i ^ 0x5au) & ((i & 3u) == 2 ? 0xe3u : 0xffu)),
              "All 256 OAM bytes arrive in order, including the retried byte");
    sdnes_cartridge_free(cartridge);
}

static void check_oam_warm_reset(bool close_put)
{
    SdnesBoard board;
    SdnesCartridge *cartridge = start_oam_fixture(&board);
    find_bus_data(&board, 0x8200, true);
    if (close_put)
        close_board_cycle(&board);
    sdnes_reset_request(&board.reset);
    close_board_cycle(&board);
    check(!board.reset.released && !board.cpu.oam_buffer_full &&
          board.ppu.primary_oam[0] == (close_put ? 0x5a : 0),
          "Warm reset drops a buffered byte unless its OAM write is already closing");
    close_board_cycle(&board);
    check(board.reset.released && board.cpu.external_address != 0x2004,
          "Reset release does not replay the cancelled DMA");
    sdnes_cartridge_free(cartridge);
}

static void check_oam_tail(unsigned int first_offset, bool dmc_before_last_put)
{
    SdnesBoard board;
    SdnesCartridge *cartridge = start_oam_fixture(&board);
    find_bus_data(&board, (uint16_t)(0x8200u + first_offset), true);
    sdnes_dmc_enable(&board.cpu.apu.dmc, true, true);
    unsigned int puts_remaining = 256u - first_offset;
    bool saw_dmc = false;
    for (unsigned int cycle = 0; cycle < 20 && (!saw_dmc || puts_remaining != 0); ++cycle) {
        if (board.cpu.bus_owner == RP2A03_DMC_READ) {
            check(!saw_dmc && (puts_remaining != 0) == dmc_before_last_put,
                  "A DMC fetch at the OAM tail has the expected order relative to the last PUT");
            saw_dmc = true;
        }
        if (board.cpu.bus_owner == RP2A03_OAM_WRITE) {
            check(puts_remaining != 0, "The OAM tail must not repeat writes");
            --puts_remaining;
        }
        close_board_cycle(&board);
    }
    check(saw_dmc && puts_remaining == 0 && board.cpu.external_address == 0x8005 &&
          board.cpu.get_cycle == dmc_before_last_put && board.ppu.primary_oam[255] == 0xa5,
          "The OAM tail delivers the final byte and resumes the CPU on the correct half-cycle");
    close_board_cycle(&board);
    check(board.cpu.external_address == 0x8006, "The next CPU cycle fetches from the resumed stream");
    sdnes_cartridge_free(cartridge);
}

int main(void)
{
    check_oam_dma(false);
    check_oam_dma(true);
    check_dmc_load();
    check_internal_status();
    check_oam_page_rmw();
    check_oam_dmc_retry();
    check_oam_warm_reset(false);
    check_oam_warm_reset(true);
    check_oam_tail(252, true);
    check_oam_tail(253, false);
    return EXIT_SUCCESS;
}
