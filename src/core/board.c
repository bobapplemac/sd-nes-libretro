#include "board.h"

bool sdnes_board_power(SdnesBoard *board, const SdnesCartridge *cartridge,
                       unsigned int startup_offset, bool starts_on_get)
{
    *board = (SdnesBoard){
        .controller_connected = {true, true},
        .cartridge = cartridge,
        .ppu_overlap_capture_transition = UINT64_MAX
    };
    if (!sdnes_ppu_power(&board->ppu, startup_offset))
        return false;
    if (cartridge != NULL) {
        board->cartridge_board = sdnes_cartridge_board(cartridge);
        board->has_mmc3 = sdnes_cartridge_is_mmc3(board->cartridge_board);
        if (board->has_mmc3)
            sdnes_mmc3_power(&board->mapper.mmc3, cartridge);
        else if (board->cartridge_board != SDNES_NROM)
            sdnes_mmc1_power(&board->mapper.mmc1);
    }
    sdnes_rp2a03_power(&board->cpu, starts_on_get);
    sdnes_bus_power(&board->cpu_data, true, 0);
    sdnes_bus_power(&board->ppu_ad, false, 0);
    sdnes_controller_power(&board->controllers[0]);
    sdnes_controller_power(&board->controllers[1]);
    return true;
}

uint8_t *sdnes_board_save_ram(SdnesBoard *board, size_t *size)
{
    if (board->cartridge_board == SDNES_MMC1_SKROM) {
        *size = sizeof board->mapper.mmc1.ram;
        return board->mapper.mmc1.ram;
    }
    if (board->cartridge_board == SDNES_MMC3_TKROM) {
        *size = sizeof board->mapper.mmc3.ram;
        return board->mapper.mmc3.ram;
    }
    *size = 0;
    return NULL;
}

unsigned int sdnes_board_next_action(const SdnesBoard *board)
{
    if (board->ppu.memory_strobes.latch_address && board->ppu_ad.resolution_pending)
        return 1;
    unsigned int cpu = sdnes_rp2a03_next_strobe(&board->cpu);
    unsigned int ppu = sdnes_ppu_next_dot(&board->ppu, board->reset.released);
    return cpu < ppu ? cpu : ppu;
}

static bool fault(SdnesBoard *board, SdnesBoardFaultKind kind, uint16_t address, SdnesBusSample sample)
{
    board->fault = (SdnesBoardFault){.kind = kind, .address = address, .sample = sample};
    return false;
}

static void settle_controllers(SdnesBoard *board, bool parallel_load)
{
    uint8_t read_port = board->cpu.controller_read_port;
    for (unsigned int port = 0; port < 2; ++port) {
        if (board->controller_connected[port])
            sdnes_controller_settle(&board->controllers[port], parallel_load, read_port == port + 1u);
    }

    int drive = SDNES_BUS_RELEASED;
    if (read_port > 0) {
        /* The connector pulls unconnected inputs high and inverts D0-D4. */
        unsigned int port = read_port - 1u;
        drive = board->controller_connected[port] &&
                !sdnes_controller_serial_data_n(&board->controllers[port]);
    }
    sdnes_bus_set_controller(&board->cpu_data, drive);
}

static void resolve_cpu_data(SdnesBoard *board)
{
    bool prg_selected = board->cartridge != NULL && board->cpu_selection == SDNES_CPU_MEMORY_PRG;
    bool nrom_write = prg_selected && !board->cpu.external_read && board->cartridge_board == SDNES_NROM;
    bool oam_wram = board->cpu_selection == SDNES_CPU_MEMORY_WRAM && board->cpu.bus_owner == RP2A03_OAM_READ;
    bool cartridge_drive = board->has_mmc3 ? board->mapper.mmc3.cpu_read_driving : prg_selected;
    bool controller_overlap = sdnes_rp2a03_controller_overlap(&board->cpu) && (cartridge_drive || oam_wram);
    uint8_t low_dominant = nrom_write ? UINT8_MAX : controller_overlap ? SDNES_CONTROLLER_DRIVE_MASK : 0;
    sdnes_bus_resolve(&board->cpu_data, low_dominant);
}

static SdnesCpuMemorySelection select_cpu_memory(uint16_t address, bool m2_high)
{
    if (!m2_high)
        return SDNES_CPU_MEMORY_IDLE;
    if (address < 0x2000)
        return SDNES_CPU_MEMORY_WRAM;
    if (address < 0x4000)
        return SDNES_CPU_MEMORY_PPU;
    if (address >= 0x8000)
        return SDNES_CPU_MEMORY_PRG;
    return SDNES_CPU_MEMORY_IDLE;
}

static bool settle_cpu_memory(SdnesBoard *board, bool controller_load, bool *restarted_rendering_read)
{
    uint16_t address = board->cpu.external_address;
    bool read = board->cpu.external_read;
    bool released = board->reset.released;
    SdnesBusSample previous = board->cpu_data.sample;
    bool m2 = sdnes_rp2a03_m2_high(&board->cpu, released);
    board->cpu_selection = select_cpu_memory(address, m2);
    bool wram_selected = board->cpu_selection == SDNES_CPU_MEMORY_WRAM;
    if (wram_selected && !read) {
        sdnes_ram_hold_write(&board->wram, address);
    } else if (!sdnes_ram_close_write(&board->wram, previous)) {
        return fault(board, SDNES_FAULT_WRAM_WRITE, board->wram.write_address, previous);
    }

    bool ppu_selected = board->cpu_selection == SDNES_CPU_MEMORY_PPU;
    SdnesPpuCpuPort port = sdnes_ppu_settle_cpu_port(&board->ppu, ppu_selected, address, read,
                                                     released, previous);
    if (port.undefined_write)
        return fault(board, SDNES_FAULT_PPU_REGISTER_WRITE,
                     (uint16_t)(0x2000u | board->ppu.selected_register), previous);
    *restarted_rendering_read = port.restarted_rendering_read;

    int external = port.data_drive;
    if (wram_selected && read)
        external = sdnes_ram_read(&board->wram, address);
    else if (board->cpu_selection == SDNES_CPU_MEMORY_PRG && board->cartridge != NULL &&
             board->cartridge_board == SDNES_NROM)
        external = sdnes_cartridge_read_prg(board->cartridge, address);
    if (board->has_mmc3) {
        SdnesMmc3 *mapper = &board->mapper.mmc3;
        if (!sdnes_mmc3_cpu(mapper, board->cartridge, address, m2, read, previous, &external))
            return fault(board, SDNES_FAULT_CARTRIDGE_WRITE, mapper->cpu_write_address, previous);
    } else if (board->cartridge_board != SDNES_NROM) {
        SdnesMmc1 *mapper = &board->mapper.mmc1;
        if (!sdnes_mmc1_cpu(mapper, board->cartridge, address, m2, read,
                           board->master_transition, previous, &external))
            return fault(board, SDNES_FAULT_CARTRIDGE_WRITE, mapper->write_address, previous);
    }
    sdnes_bus_set_external(&board->cpu_data, external);
    settle_controllers(board, controller_load);
    resolve_cpu_data(board);
    sdnes_ppu_latch_control_write(&board->ppu, released, board->cpu_data.sample);
    return true;
}

static uint16_t nametable_address(const SdnesBoard *board)
{
    if (board->cartridge_board == SDNES_NROM)
        return sdnes_cartridge_map_nametable(board->cartridge, board->ppu_address);
    if (board->has_mmc3)
        return sdnes_mmc3_nametable(&board->mapper.mmc3, board->ppu_address);
    return sdnes_mmc1_nametable(&board->mapper.mmc1, board->ppu_address);
}

static bool settle_ppu_drive(SdnesBoard *board)
{
    SdnesPpuMemoryStrobes strobes = board->ppu.memory_strobes;
    const SdnesCartridge *cartridge = board->cartridge;
    bool ciram = cartridge != NULL && (board->ppu.upper_memory_address & 0x2000u) != 0;
    int data = SDNES_BUS_RELEASED;
    if (board->has_mmc3 &&
        !sdnes_mmc3_chr(&board->mapper.mmc3, cartridge, board->ppu_address, !ciram,
                       strobes.read, strobes.write, board->ppu_ad.sample, &data))
        return fault(board, SDNES_FAULT_CARTRIDGE_CHR_WRITE, board->ppu_address, board->ppu_ad.sample);
    if (strobes.write && ciram) {
        sdnes_ram_hold_write(&board->ciram, nametable_address(board));
    } else {
        if (!sdnes_ram_close_write(&board->ciram, board->ppu_ad.sample))
            return fault(board, SDNES_FAULT_CIRAM_WRITE, board->ciram.write_address, board->ppu_ad.sample);
        if (strobes.read && cartridge != NULL) {
            if (ciram)
                data = sdnes_ram_read(&board->ciram, nametable_address(board));
            else if (board->cartridge_board == SDNES_NROM)
                data = sdnes_cartridge_read_chr(cartridge, board->ppu_address);
            else if (!board->has_mmc3)
                data = sdnes_mmc1_chr(&board->mapper.mmc1, cartridge, board->ppu_address);
        }
    }
    sdnes_bus_set_external(&board->ppu_ad, data);
    sdnes_bus_resolve(&board->ppu_ad, 0);
    return true;
}

static bool capture_low_address(SdnesBoard *board)
{
    if (board->ppu_ad.sample.known != UINT8_MAX)
        return fault(board, SDNES_FAULT_PPU_ADDRESS, board->ppu_address, board->ppu_ad.sample);
    board->ppu_address = board->ppu.upper_memory_address | board->ppu_ad.sample.value;
    return true;
}

static void update_upper_address(SdnesBoard *board)
{
    board->ppu_address = board->ppu.upper_memory_address | (board->ppu_address & 0xffu);
}

static bool settle_ppu_memory(SdnesBoard *board)
{
    if (board->has_mmc3)
        sdnes_mmc3_set_ppu_address(&board->mapper.mmc3, board->ppu.upper_memory_address);
    SdnesPpuMemoryStrobes strobes = board->ppu.memory_strobes;
    bool read_was_active = board->ppu_read_was_active;
    board->ppu_read_was_active = strobes.read;
    if (strobes.latch_address && !strobes.read) {
        /* Close writes on the old AD byte before the new address is captured. */
        return settle_ppu_drive(board) && capture_low_address(board);
    }

    if (strobes.latch_address && board->ppu.dot_boundary &&
        board->ppu_overlap_capture_transition != board->master_transition) {
        /* A new read drives AD from the old low address before overlap capture. */
        if (!read_was_active) {
            update_upper_address(board);
            if (!settle_ppu_drive(board))
                return false;
        }
        if (!capture_low_address(board))
            return false;
        board->ppu_overlap_capture_transition = board->master_transition;
    } else {
        update_upper_address(board);
    }
    return settle_ppu_drive(board);
}

static bool publish_ppu_memory(SdnesBoard *board)
{
    sdnes_bus_set_chip(&board->ppu_ad, sdnes_ppu_publish_memory(&board->ppu));
    return settle_ppu_memory(board);
}

static bool settle_reset(SdnesBoard *board)
{
    bool released = board->reset.released;
    if (!released) {
        /* Any SRAM window left after natural cycle closure is cancelled. */
        board->wram.write_open = false;
        board->ciram.write_open = false;
        if (board->has_mmc3) {
            board->mapper.mmc3.cpu_write_open = false;
            board->mapper.mmc3.chr_write_open = false;
        } else if (board->cartridge_board != SDNES_NROM) {
            board->mapper.mmc1.write_open = false;
        }
    }
    sdnes_rp2a03_apply_reset(&board->cpu, released);
    sdnes_ppu_apply_reset(&board->ppu, released);
    sdnes_bus_set_chip(&board->cpu_data, sdnes_rp2a03_publish_cycle(&board->cpu, released));
    bool restarted_read;
    return settle_cpu_memory(board, (board->cpu.controller_outputs & 1u) != 0, &restarted_read) &&
           publish_ppu_memory(board);
}

bool sdnes_board_advance(SdnesBoard *board, unsigned int transitions)
{
    if (transitions == 0 || transitions > sdnes_board_next_action(board) ||
        board->fault.kind != SDNES_FAULT_NONE)
        return false;

    board->master_transition += transitions;
    SdnesRp2a03 *cpu = &board->cpu;
    SdnesPpu *ppu = &board->ppu;
    bool released = board->reset.released;
    unsigned int phase = cpu->cycle_phase + transitions;
    bool wram_driving_oam = false;
    bool retain_controller_bits = false;
    if (phase == RP2A03_TRANSITIONS_PER_CYCLE) {
        wram_driving_oam = board->cpu_selection == SDNES_CPU_MEMORY_WRAM && cpu->bus_owner == RP2A03_OAM_READ;
        bool cartridge_drive = board->has_mmc3 ? board->mapper.mmc3.cpu_read_driving :
            board->cartridge != NULL && board->cpu_selection == SDNES_CPU_MEMORY_PRG;
        retain_controller_bits = cartridge_drive && sdnes_rp2a03_controller_overlap(cpu);
    }

    /* Both chips sample old settled data before publishing new pin values. */
    bool cartridge_irq_n = !board->has_mmc3 || !board->mapper.mmc3.irq_asserted;
    SdnesCpuTransfer transfer = sdnes_rp2a03_clock(cpu, phase, released, sdnes_ppu_nmi_n(ppu, released),
                                                    cartridge_irq_n, board->cpu_data.sample, wram_driving_oam);
    if (transfer == RP2A03_UNDEFINED_READ)
        return fault(board, SDNES_FAULT_CPU_READ, cpu->external_address, board->cpu_data.sample);
    SdnesPpuSample sample = sdnes_ppu_clock(ppu, transitions, released,
                                           board->cpu_data.sample, board->ppu_ad.sample);
    if (sample == PPU_SAMPLE_UNDEFINED_REFILL)
        return fault(board, SDNES_FAULT_PPU_REFILL, board->ppu_address, board->ppu_ad.sample);
    if (sample == PPU_SAMPLE_UNDEFINED_MEMORY_READ)
        return fault(board, SDNES_FAULT_PPU_MEMORY_READ, ppu->current_access.address, board->ppu_ad.sample);
    if (transfer == RP2A03_EXTERNAL_TRANSFER)
        sdnes_bus_retain_transfer(&board->cpu_data, retain_controller_bits);

    bool controller_load = (cpu->controller_outputs & 1u) != 0;
    bool restarted_read = false;
    ppu->master_transition = board->master_transition;
    int drive;
    if (sdnes_rp2a03_publish_strobe(cpu, released, &drive)) {
        sdnes_bus_set_chip(&board->cpu_data, drive);
        if (!settle_cpu_memory(board, controller_load, &restarted_read))
            return false;
    } else if (controller_load) {
        settle_controllers(board, true);
        resolve_cpu_data(board);
    }

    /* A CPU /CS can open a register access before the concurrent dot advances. */
    if (ppu->dot_boundary) {
        int status_drive = sdnes_ppu_advance_dot(ppu);
        if (status_drive != SDNES_BUS_RELEASED) {
            sdnes_bus_set_external(&board->cpu_data, status_drive);
            resolve_cpu_data(board);
        }
    }
    if (ppu->dot_boundary || restarted_read) {
        if (!publish_ppu_memory(board))
            return false;
    } else if (ppu->memory_strobes.latch_address && board->ppu_ad.resolution_pending) {
        if (!settle_ppu_memory(board))
            return false;
    }
    if (cpu->cycle_boundary && sdnes_reset_cycle_boundary(&board->reset))
        return settle_reset(board);
    return true;
}
