#include "rp2a03.h"

enum {
    M2_RISE_PHASE = 9,
    WRITE_DRIVE_PHASE = 12,
    NMI_SAMPLE_PHASE = 17,
    OAM_DMA_ADDRESS = 0x4014,
    APU_STATUS_ADDRESS = 0x4015,
    CONTROLLER_1_ADDRESS = 0x4016,
    CONTROLLER_2_ADDRESS = 0x4017
};

void sdnes_rp2a03_power(SdnesRp2a03 *chip, bool reset_starts_on_get)
{
    *chip = (SdnesRp2a03){
        .external_read = true,
        .get_cycle = true,
        .reset_starts_on_get = reset_starts_on_get
    };
    sdnes_cpu_power(&chip->cpu);
    sdnes_apu_power(&chip->apu);
}

void sdnes_rp2a03_apply_reset(SdnesRp2a03 *chip, bool released)
{
    if (released) {
        chip->get_cycle = chip->reset_starts_on_get;
        sdnes_cpu_prepare_reset(&chip->cpu);
        sdnes_apu_release_reset(&chip->apu, chip->get_cycle);
    } else {
        sdnes_apu_assert_reset(&chip->apu);
        chip->bus_owner = RP2A03_CORE;
        chip->oam_halt_pending = false;
        chip->oam_active = false;
        chip->oam_buffer_full = false;
        chip->dmc_halt_pending = DMC_HALT_NONE;
        chip->dmc_halt_delayed_by_write = false;
        chip->dmc_dummy_read_pending = false;
        chip->dmc_sample_get_pending = false;
        chip->controller_outputs_pending = false;
    }
}

unsigned int sdnes_rp2a03_next_strobe(const SdnesRp2a03 *chip)
{
    unsigned int phase = chip->cycle_phase;
    if (phase < M2_RISE_PHASE)
        return M2_RISE_PHASE - phase;
    if (phase < WRITE_DRIVE_PHASE && !chip->external_read)
        return WRITE_DRIVE_PHASE - phase;
    if (phase < NMI_SAMPLE_PHASE)
        return NMI_SAMPLE_PHASE - phase;
    return RP2A03_TRANSITIONS_PER_CYCLE - phase;
}

bool sdnes_rp2a03_m2_high(const SdnesRp2a03 *chip, bool reset_released)
{
    return chip->cycle_phase >= M2_RISE_PHASE && reset_released;
}

static bool dma_owns_read_pins(const SdnesRp2a03 *chip)
{
    return chip->bus_owner == RP2A03_OAM_READ || chip->bus_owner == RP2A03_DMC_READ;
}

bool sdnes_rp2a03_controller_overlap(const SdnesRp2a03 *chip)
{
    return dma_owns_read_pins(chip) && chip->controller_read_port != 0;
}

static uint16_t internal_read_address(const SdnesRp2a03 *chip)
{
    /* During DMA the internal peripheral decoder sees DMA's low address lines
       with the held core cycle's upper address lines. */
    if (dma_owns_read_pins(chip))
        return (uint16_t)((chip->cpu.bus_address & 0xffe0u) | (chip->external_address & 0x1fu));
    return chip->cpu.bus_address;
}

static int write_drive(const SdnesRp2a03 *chip, bool reset_released)
{
    if (!reset_released || chip->external_read || chip->cycle_phase < WRITE_DRIVE_PHASE)
        return SDNES_BUS_RELEASED;
    return chip->bus_owner == RP2A03_OAM_WRITE ? chip->oam_buffer : chip->cpu.bus_write_data;
}

int sdnes_rp2a03_publish_cycle(SdnesRp2a03 *chip, bool reset_released)
{
    switch (chip->bus_owner) {
    case RP2A03_OAM_READ:
        chip->external_address = (uint16_t)(((unsigned int)chip->oam_source_page << 8) |
                                           chip->oam_source_offset);
        break;
    case RP2A03_OAM_WRITE:
        chip->external_address = 0x2004;
        break;
    case RP2A03_DMC_READ:
        chip->external_address = chip->apu.dmc.reader_address;
        break;
    default:
        chip->external_address = chip->cpu.bus_address;
        break;
    }
    chip->external_read = chip->bus_owner == RP2A03_CORE ?
        chip->cpu.bus_read : chip->bus_owner != RP2A03_OAM_WRITE;

    /* Controller read select spans the whole cycle, even outside M2. */
    chip->controller_read_port = 0;
    if (reset_released && chip->external_read) {
        uint16_t address = internal_read_address(chip);
        if (address == CONTROLLER_1_ADDRESS)
            chip->controller_read_port = 1;
        else if (address == CONTROLLER_2_ADDRESS)
            chip->controller_read_port = 2;
    }
    return write_drive(chip, reset_released);
}

bool sdnes_rp2a03_publish_strobe(SdnesRp2a03 *chip, bool reset_released, int *data_drive)
{
    if (chip->cycle_boundary) {
        *data_drive = sdnes_rp2a03_publish_cycle(chip, reset_released);
        return true;
    }
    bool starts_write = chip->cycle_phase == WRITE_DRIVE_PHASE && !chip->external_read;
    *data_drive = starts_write ? write_drive(chip, reset_released) : SDNES_BUS_RELEASED;
    return chip->cycle_phase == M2_RISE_PHASE || starts_write;
}

static bool dmc_may_halt(const SdnesRp2a03 *chip)
{
    switch (chip->dmc_halt_pending) {
    case DMC_HALT_LOAD: return chip->get_cycle || chip->dmc_halt_delayed_by_write;
    case DMC_HALT_RELOAD: return !chip->get_cycle || chip->dmc_halt_delayed_by_write;
    case DMC_HALT_ABORTED_RELOAD: return !chip->get_cycle;
    default: return false;
    }
}

static void select_bus_owner(SdnesRp2a03 *chip)
{
    if (chip->apu.dmc.stop_reader_at_boundary) {
        /* A GET can empty the buffer just before the stop and pending reload
           reach PUT. A transfer that already halted still owns its bus cycle. */
        bool aborts_reload = !chip->get_cycle &&
                             chip->dmc_halt_pending == DMC_HALT_RELOAD &&
                             !chip->dmc_halt_delayed_by_write;
        chip->dmc_halt_pending = aborts_reload ? DMC_HALT_ABORTED_RELOAD : DMC_HALT_NONE;
        chip->dmc_halt_delayed_by_write = false;
    }
    if (chip->apu.dmc.halt_request != DMC_HALT_NONE) {
        chip->dmc_halt_pending = chip->apu.dmc.halt_request;
        chip->dmc_halt_delayed_by_write = false;
    }

    chip->bus_owner = RP2A03_CORE;
    bool dmc_halt = dmc_may_halt(chip);
    if (!chip->cpu.bus_read) {
        /* Writes cannot be held. An aborted reload has a single opportunity. */
        if (dmc_halt) {
            if (chip->dmc_halt_pending == DMC_HALT_ABORTED_RELOAD)
                chip->dmc_halt_pending = DMC_HALT_NONE;
            else
                chip->dmc_halt_delayed_by_write = true;
        }
        return;
    }
    bool dma_was_holding = chip->oam_active || chip->dmc_dummy_read_pending ||
                           chip->dmc_sample_get_pending;

    if (chip->oam_halt_pending) {
        chip->oam_halt_pending = false;
        chip->oam_active = true;
        chip->oam_source_offset = 0;
    }
    if (dmc_halt) {
        chip->dmc_dummy_read_pending = chip->dmc_halt_pending != DMC_HALT_ABORTED_RELOAD;
        chip->dmc_halt_pending = DMC_HALT_NONE;
        chip->dmc_halt_delayed_by_write = false;
    } else if (chip->dmc_sample_get_pending && chip->get_cycle) {
        chip->bus_owner = RP2A03_DMC_READ;
        return;
    } else if (chip->dmc_dummy_read_pending) {
        /* An overlapping OAM transfer can supply the DMC dummy cycle. */
        chip->dmc_dummy_read_pending = false;
        chip->dmc_sample_get_pending = true;
    }

    if (chip->oam_active && dma_was_holding) {
        if (chip->get_cycle && !chip->oam_buffer_full) {
            chip->bus_owner = RP2A03_OAM_READ;
            return;
        }
        if (!chip->get_cycle && chip->oam_buffer_full) {
            chip->bus_owner = RP2A03_OAM_WRITE;
            return;
        }
    }
    if (chip->oam_active || dma_was_holding || dmc_halt)
        chip->bus_owner = RP2A03_HELD_CORE_READ;
}

static SdnesCpuTransfer service_core_read(SdnesRp2a03 *chip, SdnesBusSample bus, bool held)
{
    bool external = chip->cpu.bus_address != APU_STATUS_ADDRESS;
    uint8_t data;
    if (external) {
        if (bus.known != UINT8_MAX)
            return RP2A03_UNDEFINED_READ;
        chip->internal_data = bus.value;
        data = chip->internal_data;
    } else {
        /* $4015 supplies only the internal data path. The external bus floats. */
        data = sdnes_apu_read_status(&chip->apu, chip->internal_data);
    }
    if (!held)
        sdnes_cpu_complete_cycle(&chip->cpu, data);
    return external ? RP2A03_EXTERNAL_TRANSFER : RP2A03_NO_TRANSFER;
}

static bool sample_dma_read(SdnesRp2a03 *chip, SdnesBusSample bus, bool wram_driving_oam,
                            uint8_t *sample)
{
    if (internal_read_address(chip) == APU_STATUS_ADDRESS) {
        uint8_t retained = chip->internal_data;
        if (wram_driving_oam && (bus.known & bus.driven & 0x20u) != 0)
            retained = (retained & 0xdfu) | (bus.value & 0x20u);
        *sample = sdnes_apu_read_status(&chip->apu, retained);
        return true;
    }
    if (bus.known != UINT8_MAX)
        return false;
    *sample = bus.value;
    return true;
}

static SdnesCpuTransfer complete_dma_cycle(SdnesRp2a03 *chip, SdnesBusSample bus,
                                           bool wram_driving_oam)
{
    uint8_t data;
    sdnes_cpu_hold_read(&chip->cpu);
    switch (chip->bus_owner) {
    case RP2A03_HELD_CORE_READ:
        return service_core_read(chip, bus, true);
    case RP2A03_OAM_READ:
        if (!sample_dma_read(chip, bus, wram_driving_oam, &data))
            return RP2A03_UNDEFINED_READ;
        chip->oam_buffer = data;
        chip->oam_buffer_full = true;
        return RP2A03_EXTERNAL_TRANSFER;
    case RP2A03_OAM_WRITE:
        chip->oam_buffer_full = false;
        chip->oam_active = ++chip->oam_source_offset != 256;
        return RP2A03_EXTERNAL_TRANSFER;
    case RP2A03_DMC_READ:
        if (!sample_dma_read(chip, bus, false, &data))
            return RP2A03_UNDEFINED_READ;
        sdnes_dmc_fetch(&chip->apu.dmc, data);
        chip->dmc_sample_get_pending = false;
        return RP2A03_EXTERNAL_TRANSFER;
    default:
        return RP2A03_NO_TRANSFER;
    }
}

static SdnesCpuTransfer complete_cycle(SdnesRp2a03 *chip, SdnesBusSample bus, bool wram_driving_oam,
                                        bool cartridge_irq_n)
{
    sdnes_cpu_sample_irq(&chip->cpu, cartridge_irq_n && !chip->apu.frame_interrupt_requested &&
                                    !chip->apu.dmc.interrupt_requested);
    if (chip->bus_owner != RP2A03_CORE)
        return complete_dma_cycle(chip, bus, wram_driving_oam);
    if (chip->cpu.bus_read)
        return service_core_read(chip, bus, false);

    uint16_t address = chip->cpu.bus_address;
    uint8_t data = chip->cpu.bus_write_data;
    chip->internal_data = data;
    if (address == CONTROLLER_1_ADDRESS) {
        chip->pending_controller_outputs = data & 7u;
        chip->controller_outputs_pending = true;
    } else if (address == OAM_DMA_ADDRESS) {
        chip->oam_source_page = data;
        chip->oam_halt_pending = true;
    } else if (address >= 0x4000 && address <= 0x4017) {
        sdnes_apu_write(&chip->apu, address, data, chip->get_cycle);
    }
    sdnes_cpu_complete_cycle(&chip->cpu, 0);
    return RP2A03_EXTERNAL_TRANSFER;
}

SdnesCpuTransfer sdnes_rp2a03_clock(SdnesRp2a03 *chip, unsigned int phase,
                                   bool reset_released, bool nmi_n, bool cartridge_irq_n,
                                   SdnesBusSample previous_data, bool wram_driving_oam)
{
    if (phase == NMI_SAMPLE_PHASE && reset_released)
        sdnes_cpu_sample_nmi(&chip->cpu, nmi_n);

    chip->cycle_phase = phase == RP2A03_TRANSITIONS_PER_CYCLE ? 0u : phase;
    chip->cycle_boundary = chip->cycle_phase == 0;
    if (!chip->cycle_boundary || !reset_released)
        return RP2A03_NO_TRANSFER;

    SdnesCpuTransfer transfer = complete_cycle(chip, previous_data, wram_driving_oam, cartridge_irq_n);
    if (transfer == RP2A03_UNDEFINED_READ)
        return transfer;

    chip->get_cycle = !chip->get_cycle;
    sdnes_apu_clock(&chip->apu, chip->get_cycle);
    select_bus_owner(chip);
    if (!chip->get_cycle && chip->controller_outputs_pending) {
        /* OUT0-2 publish only on entry to PUT. */
        chip->controller_outputs = chip->pending_controller_outputs;
        chip->controller_outputs_pending = false;
    }
    return transfer;
}
