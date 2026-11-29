#include "board.h"
#include "nrom_fixture.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CHECKPOINT_INTERVAL = 65536, PRESS_EDGE = 123, RESET_EDGE = 2601233, RELEASE_EDGE = 2601407 };

typedef struct {
    char cpu[1024];
    char ppu[512];
    char audio[512];
    bool a12;
    bool irq_n;
} BoardRecord;

static const char *boolean(bool bit)
{
    return bit ? "True" : "False";
}

static void format_bus(char *text, size_t size, SdnesBusSample bus)
{
    snprintf(text, size, "BusValue { Value = %u, Driven = %u, Known = %u, Conflict = %u }",
             (unsigned int)bus.value, (unsigned int)bus.driven, (unsigned int)bus.known,
             (unsigned int)bus.conflict);
}

static void read_cpu(char *text, size_t size, const SdnesBoard *board)
{
    const SdnesRp2a03 *chip = &board->cpu;
    const SdnesCpu *cpu = &chip->cpu;
    bool released = board->reset.released;
    char data[128];
    char oam_offset[8] = "";
    char oam_data[8] = "";
    format_bus(data, sizeof data, board->cpu_data.sample);
    if (chip->oam_active)
        snprintf(oam_offset, sizeof oam_offset, "%u", (unsigned int)chip->oam_source_offset);
    if (chip->oam_buffer_full)
        snprintf(oam_data, sizeof oam_data, "%u", (unsigned int)chip->oam_buffer);

    snprintf(text, size,
             "CpuBehavior { Address = %u, Read = %s, TransferActive = %s, WritableRam = %s, "
             "CartridgeSelected = %s, PpuRegisterSelected = %s, Data = %s, InternalData = %u, "
             "Pc = %u, A = %u, X = %u, Y = %u, Stack = %u, Status = %u, OpcodeFetch = %s, "
             "Reset = %s, Nmi = %s, NmiAccepted = %s, IrqSampled = %s, IrqAccepted = %s, "
             "Held = %s, OamRead = %s, OamWrite = %s, DmcRead = %s, Get = %s, "
             "OamOffset = %s, OamData = %s, ControllerOutputs = %u, Controller1 = %u, Controller2 = %u }",
             (unsigned int)chip->external_address, boolean(chip->external_read),
             boolean(sdnes_rp2a03_m2_high(chip, released)), boolean(board->cpu_selection == SDNES_CPU_MEMORY_WRAM),
             boolean(board->cpu_selection == SDNES_CPU_MEMORY_PRG), boolean(board->cpu_selection == SDNES_CPU_MEMORY_PPU),
             data, (unsigned int)chip->internal_data,
             (unsigned int)cpu->pc, (unsigned int)cpu->a, (unsigned int)cpu->x, (unsigned int)cpu->y,
             (unsigned int)cpu->stack_pointer, (unsigned int)cpu->status, boolean(cpu->cycle == CPU_FETCH_OPCODE),
             boolean(!released), boolean(!sdnes_ppu_nmi_n(&board->ppu, released)),
             boolean(cpu->accepted_interrupt == CPU_INTERRUPT_NMI), boolean(cpu->irq_level_sampled),
             boolean(cpu->accepted_interrupt == CPU_INTERRUPT_IRQ), boolean(chip->bus_owner != RP2A03_CORE),
             boolean(chip->bus_owner == RP2A03_OAM_READ), boolean(chip->bus_owner == RP2A03_OAM_WRITE),
             boolean(chip->bus_owner == RP2A03_DMC_READ), boolean(chip->get_cycle), oam_offset, oam_data,
             (unsigned int)chip->controller_outputs, (unsigned int)board->controllers[0].shift_register,
             (unsigned int)board->controllers[1].shift_register);
}

static void read_ppu(char *text, size_t size, const SdnesBoard *board)
{
    const SdnesPpu *ppu = &board->ppu;
    bool read = ppu->memory_strobes.read;
    bool write = ppu->memory_strobes.write;
    char address[8] = "";
    char data[128] = "";
    if (read || write) {
        snprintf(address, sizeof address, "%u", (unsigned int)board->ppu_address);
        format_bus(data, sizeof data, board->ppu_ad.sample);
    }
    snprintf(text, size,
             "PpuBehavior { Scanline = %u, Dot = %u, OddFrame = %s, Vblank = %s, "
             "SpriteZeroHit = %s, Overflow = %s, MemoryRead = %s, MemoryWrite = %s, Address = %s, "
             "Data = %s, Control = %u, Mask = %u, OamAddress = %u, VramAddress = %u, ReadBuffer = %u }",
             ppu->scanline, ppu->dot, boolean(ppu->odd_frame), boolean(ppu->vblank),
             boolean(ppu->sprite_zero_hit), boolean(ppu->sprite_overflow), boolean(read), boolean(write),
             address, data, (unsigned int)ppu->control, (unsigned int)ppu->mask,
             (unsigned int)ppu->oam_address, (unsigned int)ppu->v, (unsigned int)ppu->vram_read_buffer);
}

static void read_audio(char *text, size_t size, const SdnesRp2a03 *chip)
{
    const SdnesApu *apu = &chip->apu;
    SdnesAudioLevels levels = sdnes_apu_levels(apu);
    snprintf(text, size,
             "AudioBehavior { Levels = AudioLevels { Pulse1 = %u, Pulse2 = %u, Triangle = %u, "
             "Noise = %u, Dmc = %u }, FrameIrq = %s, DmcIrq = %s, FrameSequenceAge = %u, "
             "FiveStepMode = %s, DmcAddress = %u, DmcSampleGetPending = %s }",
             (unsigned int)levels.pulse1, (unsigned int)levels.pulse2, (unsigned int)levels.triangle,
             (unsigned int)levels.noise, (unsigned int)levels.dmc, boolean(apu->frame_interrupt_requested),
             boolean(apu->dmc.interrupt_requested), (unsigned int)apu->frame_age,
             boolean(apu->five_step_mode), (unsigned int)apu->dmc.reader_address,
             boolean(chip->dmc_sample_get_pending));
}

static void read_board(BoardRecord *record, const SdnesBoard *board)
{
    read_cpu(record->cpu, sizeof record->cpu, board);
    read_ppu(record->ppu, sizeof record->ppu, board);
    read_audio(record->audio, sizeof record->audio, &board->cpu);
    if (board->has_mmc3) {
        record->a12 = board->mapper.mmc3.a12;
        record->irq_n = !board->mapper.mmc3.irq_asserted;
    }
}

static void write_mapper_pins(unsigned int edge, const BoardRecord *record)
{
    printf("%u MMC3 MapperPins { A12 = %s, IrqN = %s }\n", edge,
           boolean(record->a12), boolean(record->irq_n));
}

static void write_memory(unsigned int edge, const char *name, const uint8_t *bytes, size_t length)
{
    static const char hex[] = "0123456789ABCDEF";
    char output[SDNES_MMC3_RAM_SIZE * 2 + 1];
    for (size_t i = 0; i < length; ++i) {
        output[2u * i] = hex[bytes[i] >> 4];
        output[2u * i + 1u] = hex[bytes[i] & 0x0fu];
    }
    output[length * 2u] = '\0';
    printf("%u %s %s\n", edge, name, output);
}

static unsigned int advance_size(const SdnesBoard *board, unsigned int edge, unsigned int end)
{
    unsigned int next_input = end;
    if (edge < PRESS_EDGE)
        next_input = PRESS_EDGE;
    else if (edge < RESET_EDGE)
        next_input = RESET_EDGE;
    else if (edge < RELEASE_EDGE)
        next_input = RELEASE_EDGE;
    unsigned int advance = sdnes_board_next_action(board);
    unsigned int until_checkpoint = CHECKPOINT_INTERVAL - edge % CHECKPOINT_INTERVAL;
    if (advance > until_checkpoint)
        advance = until_checkpoint;
    if (advance > next_input - edge)
        advance = next_input - edge;
    if (advance > end - edge)
        advance = end - edge;
    return advance;
}

static int replay(SdnesBoard *board, unsigned int end, unsigned int detail_start, bool inject_fault)
{
    BoardRecord records[2];
    unsigned int current = 0;
    read_board(&records[current], board);
    if (detail_start == 0 && board->has_mmc3)
        write_mapper_pins(0, &records[current]);
    if (detail_start == 0)
        printf("0 Power SettledBehavior { Cpu = %s, Ppu = %s, Audio = %s, Pixel =  }\n",
               records[current].cpu, records[current].ppu, records[current].audio);

    unsigned int edge = 0;
    while (edge < end) {
        unsigned int advance = advance_size(board, edge, end);
        edge += advance;
        switch (edge) {
        case PRESS_EDGE: board->controllers[0].buttons = inject_fault ? 0x82 : 0x81; break;
        case RESET_EDGE: sdnes_reset_request(&board->reset); break;
        case RELEASE_EDGE: board->controllers[0].buttons = 0; break;
        }
        if (!sdnes_board_advance(board, advance)) {
            printf("%u Fault %d at $%04x\n", edge, (int)board->fault.kind, (unsigned int)board->fault.address);
            return 2;
        }

        const BoardRecord *previous = &records[current];
        current ^= 1u;
        BoardRecord *record = &records[current];
        read_board(record, board);
        if (edge < detail_start)
            continue;
        if (board->cpu.cycle_boundary || strcmp(record->cpu, previous->cpu) != 0)
            printf("%u CPU %s\n", edge, record->cpu);
        if (strcmp(record->ppu, previous->ppu) != 0)
            printf("%u PPU %s\n", edge, record->ppu);
        if (board->has_mmc3 && (record->a12 != previous->a12 || record->irq_n != previous->irq_n))
            write_mapper_pins(edge, record);
        if (strcmp(record->audio, previous->audio) != 0)
            printf("%u APU %s\n", edge, record->audio);
        if (board->ppu.pixel_valid) {
            SdnesPixel pixel = board->ppu.pixel;
            printf("%u Pixel DigitalPixel { X = %u, Y = %u, Color = %u, Emphasis = %u }\n",
                   edge, (unsigned int)pixel.x, (unsigned int)pixel.y, (unsigned int)pixel.color,
                   (unsigned int)pixel.emphasis);
        }
        if (edge % CHECKPOINT_INTERVAL == 0 || edge == end) {
            write_memory(edge, "WRAM", board->wram.bytes, sizeof board->wram.bytes);
            write_memory(edge, "CIRAM", board->ciram.bytes, sizeof board->ciram.bytes);
            write_memory(edge, "OAM", board->ppu.primary_oam, sizeof board->ppu.primary_oam);
            if (sdnes_cartridge_mmc3_has_prg_ram(board->cartridge_board))
                write_memory(edge, "PRG-RAM", board->mapper.mmc3.ram, sizeof board->mapper.mmc3.ram);
            write_memory(edge, "Palette", board->ppu.palette, sizeof board->ppu.palette);
        }
    }
    return EXIT_SUCCESS;
}

static bool parse_unsigned(const char *text, unsigned int *result)
{
    if (*text < '0' || *text > '9')
        return false;
    char *tail;
    errno = 0;
    unsigned long number = strtoul(text, &tail, 10);
    if (errno != 0 || *tail != '\0' || number > UINT_MAX)
        return false;
    *result = (unsigned int)number;
    return true;
}

int main(int argc, char **argv)
{
    bool inject_fault = argc > 1 && strcmp(argv[1], "--test-button-fault") == 0;
    if (inject_fault) {
        ++argv;
        --argc;
    }
    unsigned int offset;
    unsigned int end;
    unsigned int detail_start;
    if (argc != 5 || !parse_unsigned(argv[1], &offset) || !parse_unsigned(argv[2], &end) ||
        !parse_unsigned(argv[3], &detail_start) || end == 0 || detail_start > end) {
        fputs("Usage: board_probe <offset> <end-edge> <detail-start> <workload>\n", stderr);
        return EXIT_FAILURE;
    }
    SdnesCartridge *cartridge;
    if (sdnes_fixture_load(argv[4], &cartridge) != SDNES_CARTRIDGE_OK) {
        fprintf(stderr, "Could not load fixture: %s\n", argv[4]);
        return EXIT_FAILURE;
    }
    SdnesBoard board;
    int result = EXIT_FAILURE;
    if (sdnes_board_power(&board, cartridge, offset, true)) {
        if (setvbuf(stdout, NULL, _IOFBF, 64 * 1024) != 0)
            fputs("Could not set probe output buffer\n", stderr);
        else
            result = replay(&board, end, detail_start, inject_fault);
    }
    sdnes_cartridge_free(cartridge);
    if (fflush(stdout) != 0)
        return EXIT_FAILURE;
    return result;
}
