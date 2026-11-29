#include "rp2a03.h"

#include <stdio.h>
#include <stdlib.h>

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

int main(void)
{
    check_oam_dma(false);
    check_oam_dma(true);
    check_dmc_load();
    check_internal_status();
    return EXIT_SUCCESS;
}
