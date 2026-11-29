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

static SdnesCartridge *load_board(SdnesBoard *board, const uint8_t *program, size_t length,
                                 unsigned int sample_offset, int sample)
{
    enum { HEADER = 16, PRG = 16384, CHR = 8192 };
    uint8_t image[HEADER + PRG + CHR] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    uint8_t *prg = image + HEADER;
    memset(prg, 0xea, PRG);
    memcpy(prg, program, length);
    for (unsigned int byte = 0; byte < 256; ++byte)
        prg[0x200u + byte] = (uint8_t)(byte ^ 0x5au);
    if (sample != SDNES_BUS_RELEASED) {
        check(length <= sample_offset && sample_offset < PRG, "The sample must follow the test program");
        prg[sample_offset] = (uint8_t)sample;
    }
    prg[0x3ffc] = 0;
    prg[0x3ffd] = 0x80;
    SdnesCartridge *cartridge = NULL;
    check(sdnes_cartridge_load(image, sizeof image, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_board_power(board, cartridge, 0, true), "Power on the independent NROM DMA fixture");
    return cartridge;
}

static SdnesCartridge *start_board(SdnesBoard *board, const uint8_t *program, size_t length)
{
    return load_board(board, program, length, 0, SDNES_BUS_RELEASED);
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
    fprintf(stderr, "CPU did not reach $%04x (%s) in the DMA fixture\n",
            (unsigned int)address, read ? "read" : "write");
    exit(EXIT_FAILURE);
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

static void set_held_read(SdnesBoard *board, uint16_t address)
{
    sdnes_cpu_fetch_at(&board->cpu.cpu, address);
    sdnes_bus_set_chip(&board->cpu_data, sdnes_rp2a03_publish_cycle(&board->cpu, board->reset.released));
}

static void check_wram_overlap(uint8_t bit_five)
{
    const uint8_t program[] = {
        0xa9, 0x04, 0x8d, 0x15, 0x40,    /* Enable triangle length. */
        0xa9, 0x18, 0x8d, 0x0b, 0x40,    /* Load triangle length. */
        0xa9, bit_five, 0x8d, 0x15, 0x02, /* Set D5 in the $0215 source byte. */
        0xa9, 0xff, 0x8d, 0x16, 0x02,    /* Set the $0216 source byte. */
        0xa9, 0x02, 0x8d, 0x14, 0x40, 0xea
    };
    SdnesBoard board;
    SdnesCartridge *cartridge = start_board(&board, program, sizeof program);
    find_bus_data(&board, 0x4014, false);
    close_board_cycle(&board);
    check(board.cpu.bus_owner == RP2A03_HELD_CORE_READ, "OAM halts the CPU before reading the source page");
    set_held_read(&board, 0x4000);

    find_bus_data(&board, 0x0215, true);
    check(board.cpu.controller_read_port == 0 && (board.cpu.internal_data & 0x20u) == 0 &&
          board.cpu_data.sample.driven == UINT8_MAX && (board.cpu_data.sample.value & 0x20u) == bit_five,
          "A held APU status read observes WRAM D5 on the external bus");
    close_board_cycle(&board);
    check(board.cpu.bus_owner == RP2A03_OAM_WRITE, "OAM schedules the APU status byte on PUT");
    close_board_cycle(&board);
    check(board.ppu.primary_oam[0x15] == (0x04u | bit_five), "The OAM copy combines triangle status and WRAM D5");

    find_bus_data(&board, 0x0216, true);
    SdnesBusSample bus = board.cpu_data.sample;
    check(board.cpu.controller_read_port == 1 && bus.driven == UINT8_MAX && bus.known == UINT8_MAX &&
          bus.conflict == 0x1f && bus.value == 0xe0, "The WRAM and controller overlap resolves all five low lines");
    close_board_cycle(&board);
    check(board.cpu.controller_read_port == 0 && board.cpu.bus_owner == RP2A03_OAM_WRITE,
          "The controller read ends when the OAM write starts");
    close_board_cycle(&board);
    check(board.ppu.primary_oam[0x16] == 0xe0, "OAM receives the resolved controller and WRAM byte");
    sdnes_cartridge_free(cartridge);
}

static void prepare_dmc(SdnesDmc *dmc, uint8_t length, unsigned int fetched, unsigned int lead_cycles)
{
    sdnes_dmc_write(dmc, 0x4010, 0x0f);
    sdnes_dmc_write(dmc, 0x4013, length);
    sdnes_dmc_enable(dmc, true, true);
    for (unsigned int i = 0; i < fetched; ++i)
        sdnes_dmc_fetch(dmc, 0);
    for (unsigned int i = 0; i < 428 + 7 * 54 - lead_cycles; ++i)
        sdnes_dmc_clock(dmc);
}

static void check_dmc_address_paths(unsigned int offset)
{
    static const uint8_t program[] = {0xad, 0x16, 0x40, 0xea}; /* LDA $4016; NOP */
    SdnesBoard board;
    SdnesCartridge *cartridge = load_board(&board, program, sizeof program, offset, 0xbf);
    close_board_cycle(&board);
    check(board.cpu.get_cycle, "The CPU begins the address fetch on GET");
    set_held_read(&board, 0x8000);
    prepare_dmc(&board.cpu.apu.dmc, 2, offset, 3);

    for (unsigned int i = 0; i < 3; ++i)
        close_board_cycle(&board);
    check(board.cpu.external_address == 0x4016 && board.cpu.controller_read_port == 1,
          "The original CPU read selects controller port 1");
    close_board_cycle(&board);
    close_board_cycle(&board);
    check(board.cpu.controller_read_port == 1, "The held alignment cycles retain that controller selection");
    close_board_cycle(&board);
    uint16_t sample_address = (uint16_t)(0xc000u | offset);
    check(board.cpu.cpu.bus_address == 0x4016 && board.cpu.external_address == sample_address &&
          board.cpu.controller_read_port == offset - 0x15u,
          "The DMC address selects the internal status register or the corresponding controller port");
    find_bus_data(&board, sample_address, true);
    SdnesBusSample bus = board.cpu_data.sample;
    if (offset == 0x15) {
        board.cpu.apu.frame_interrupt_status = true;
        board.cpu.apu.frame_interrupt_requested = true;
        check(bus.value == 0xbf, "The ROM byte remains on the bus during the simultaneous APU status read");
        close_board_cycle(&board);
        check(!board.cpu.apu.frame_interrupt_requested, "The internal status read acknowledges the frame IRQ");
    } else {
        check(bus.value == 0xa0 && bus.conflict == 0x1f && bus.known == UINT8_MAX,
              "The selected controller pulls the five overlapping lines low on the ROM bus");
    }
    sdnes_cartridge_free(cartridge);
}

static void check_dmc_controller_overlap(uint8_t rom_d0)
{
    static const uint8_t program[] = {0xad, 0x00, 0x40, 0x4c, 0x03, 0x80}; /* LDA $4000; JMP $8003 */
    SdnesBoard board;
    SdnesCartridge *cartridge = load_board(&board, program, sizeof program, 0x16, rom_d0);
    close_board_cycle(&board);
    check(board.cpu.get_cycle, "The CPU starts on GET");
    board.controllers[0].buttons = 1;
    sdnes_controller_settle(&board.controllers[0], true, false);
    set_held_read(&board, 0x8000);

    SdnesDmc *dmc = &board.cpu.apu.dmc;
    prepare_dmc(dmc, 2, 0x16, 3);
    sdnes_dmc_write(dmc, 0x4011, 64);

    for (unsigned int i = 0; i < 6; ++i)
        close_board_cycle(&board);
    check(board.cpu.cpu.bus_address == 0x4000 && board.cpu.external_address == 0xc016,
          "The DMC sample address and held CPU address coexist");
    find_bus_data(&board, 0xc016, true);
    check(board.cpu.controller_read_port == 1 && board.cpu_data.sample.driven == UINT8_MAX &&
          board.cpu_data.sample.conflict == (1u ^ rom_d0),
          "The DMC address selects the controller and records contention with ROM D0");
    close_board_cycle(&board);
    check(dmc->buffer_full && board.cpu.controller_read_port == 0 &&
          board.cpu.external_address == 0x4000 && board.cpu_data.sample.driven == 0 &&
          board.cpu_data.sample.value == 1, "The resumed CPU sees the retained controller D0");
    close_board_cycle(&board);
    check(board.cpu.cpu.a == 1, "The resumed CPU consumes the retained controller byte");

    for (unsigned int i = 0; i < 8 * 54 && dmc->buffer_full; ++i)
        close_board_cycle(&board);
    check(!dmc->buffer_full && dmc->bits_remaining == 8, "The captured DMA byte reaches the DMC shifter");
    int old_level = dmc->level;
    for (unsigned int i = 0; i < 54; ++i)
        close_board_cycle(&board);
    check(dmc->bits_remaining == 7 && (int)dmc->level - old_level == (rom_d0 ? 2 : -2),
          "The DMC DAC follows ROM D0 even when the CPU retained controller D0");
    sdnes_cartridge_free(cartridge);
}

static void check_aborted_reload(bool cpu_write, bool explicit_stop)
{
    const uint8_t program[] = {cpu_write ? 0x8d : 0xad, 0x10, 0x00, 0xea}; /* STA/LDA $0010; NOP */
    SdnesBoard board;
    SdnesCartridge *cartridge = start_board(&board, program, sizeof program);
    close_board_cycle(&board);
    set_held_read(&board, 0x8000);

    SdnesDmc *dmc = &board.cpu.apu.dmc;
    prepare_dmc(dmc, explicit_stop ? 1 : 0, explicit_stop ? 1 : 0, explicit_stop ? 2 : 3);
    if (explicit_stop)
        sdnes_dmc_enable(dmc, false, true);
    close_board_cycle(&board);
    if (!explicit_stop)
        sdnes_dmc_fetch(dmc, 0xff);
    close_board_cycle(&board);
    close_board_cycle(&board);
    check(board.cpu.external_address == 0x0010 && board.cpu.external_read != cpu_write,
          "The DMC reload reaches its halt opportunity during the selected CPU access");

    close_board_cycle(&board);
    check(board.cpu.external_address == (cpu_write ? 0x8003 : 0x0010),
          "An aborted reload can hold a read but cannot delay the simultaneous write");
    close_board_cycle(&board);
    check(board.cpu.external_address == (cpu_write ? 0x8004 : 0x8003) && !dmc->buffer_full,
          "The aborted reload does not fetch a byte after its one halt opportunity");
    sdnes_cartridge_free(cartridge);
}

static void check_dmc_stop_after_halt(void)
{
    static const uint8_t program[] = {0xad, 0x10, 0x00, 0xea}; /* LDA $0010; NOP */
    SdnesBoard board;
    SdnesCartridge *cartridge = start_board(&board, program, sizeof program);
    close_board_cycle(&board);
    set_held_read(&board, 0x8000);
    SdnesDmc *dmc = &board.cpu.apu.dmc;
    prepare_dmc(dmc, 1, 1, 2);
    close_board_cycle(&board);
    close_board_cycle(&board);
    sdnes_dmc_enable(dmc, false, true);
    close_board_cycle(&board);
    check(board.cpu.external_address == 0x0010, "The selected CPU read coincides with the delayed DMC stop");
    close_board_cycle(&board);
    close_board_cycle(&board);
    check(dmc->bytes_remaining == 0 && board.cpu.external_address == 0x0010,
          "The stopped reader leaves the CPU held up to the scheduled GET");
    close_board_cycle(&board);
    check(board.cpu.external_address == 0xc001 && board.cpu.bus_owner == RP2A03_DMC_READ,
          "Once the DMC halted the CPU, the physical sample read still takes place");
    close_board_cycle(&board);
    check(!dmc->buffer_full && board.cpu.external_address == 0x0010,
          "The stopped reader discards the fetched byte and releases the CPU");
    close_board_cycle(&board);
    check(board.cpu.external_address == 0x8003, "The released CPU completes its held read");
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
    check_wram_overlap(0);
    check_wram_overlap(0x20);
    check_dmc_address_paths(0x15);
    check_dmc_address_paths(0x16);
    check_dmc_address_paths(0x17);
    check_dmc_controller_overlap(0);
    check_dmc_controller_overlap(1);
    check_aborted_reload(false, false);
    check_aborted_reload(true, false);
    check_aborted_reload(false, true);
    check_aborted_reload(true, true);
    check_dmc_stop_after_halt();
    return EXIT_SUCCESS;
}
