#include "state.h"

#include <float.h>
#include <limits.h>
#include <string.h>

/* Version 1 uses fixed-width little-endian fields and IEEE binary32 audio.
   The field order below is the wire format. Never serialize struct padding
   or process pointers. Reserve space so the size is fixed for all boards. */
_Static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 &&
               FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128, "Save states require binary32");
_Static_assert(UINT_MAX == UINT32_MAX, "Save states require 32-bit unsigned int");

enum { STATE_HEADER_SIZE = 24 };
static const uint8_t state_magic[8] = {'S', 'D', 'N', 'E', 'S', 'S', 'T', 1};

typedef struct {
    const uint8_t *input;
    uint8_t *output;
    size_t position;
    bool invalid;
} StateIo;

static uint64_t number(StateIo *io, uint64_t value, size_t width)
{
    if (width > SDNES_STATE_SIZE - io->position) {
        io->invalid = true;
        return 0;
    }
    if (io->input != NULL) {
        value = 0;
        for (size_t byte = 0; byte < width; ++byte)
            value |= (uint64_t)io->input[io->position + byte] << (8u * byte);
    } else {
        for (size_t byte = 0; byte < width; ++byte)
            io->output[io->position + byte] = (uint8_t)(value >> (8u * byte));
    }
    io->position += width;
    return value;
}

static void bytes(StateIo *io, uint8_t *data, size_t length)
{
    if (length > SDNES_STATE_SIZE - io->position) {
        io->invalid = true;
        return;
    }
    if (io->input != NULL)
        memcpy(data, io->input + io->position, length);
    else
        memcpy(io->output + io->position, data, length);
    io->position += length;
}

static void u8(StateIo *io, uint8_t *value) { *value = (uint8_t)number(io, *value, 1); }
static void u16(StateIo *io, uint16_t *value) { *value = (uint16_t)number(io, *value, 2); }
static void u32(StateIo *io, uint32_t *value) { *value = (uint32_t)number(io, *value, 4); }
static void u64(StateIo *io, uint64_t *value) { *value = number(io, *value, 8); }

static void flag(StateIo *io, bool *value)
{
    uint64_t bit = number(io, *value, 1);
    io->invalid |= bit > 1;
    *value = bit != 0;
}

static void drive(StateIo *io, int *value)
{
    /* Zero denotes a released bus. One through 256 encode a drive byte. */
    uint64_t encoded = number(io, (uint64_t)(*value + 1), 2);
    if (encoded > 256)
        io->invalid = true;
    else
        *value = (int)encoded - 1;
}

static void real(StateIo *io, float *value)
{
    uint32_t bits;
    memcpy(&bits, value, sizeof bits);
    u32(io, &bits);
    memcpy(value, &bits, sizeof bits);
    /* The mixer and filter histories have a small finite range. */
    io->invalid |= !(*value >= -8.0f && *value <= 8.0f);
}

/* Check enum bytes before converting them to their declared type. */
#define ENUM_FIELD(field, type, last) do { \
    uint64_t code = number(io, (uint64_t)(field), 1); \
    if (code > (last)) io->invalid = true; \
    else (field) = (type)code; \
} while (0)

static void state_controller(StateIo *io, SdnesController *s)
{
    u8(io, &s->buttons);
    u8(io, &s->shift_register);
    flag(io, &s->previous_parallel_load);
    flag(io, &s->was_selected);
}

static void state_reset(StateIo *io, SdnesReset *s)
{
    flag(io, &s->released);
    flag(io, &s->warm_requested);
}

static void state_ram(StateIo *io, SdnesRam *s)
{
    bytes(io, s->bytes, sizeof s->bytes);
    u16(io, &s->write_address);
    flag(io, &s->write_open);
}

static void state_bus_sample(StateIo *io, SdnesBusSample *s)
{
    u8(io, &s->value);
    u8(io, &s->driven);
    u8(io, &s->known);
    u8(io, &s->conflict);
}

static void state_bus(StateIo *io, SdnesBus *s)
{
    state_bus_sample(io, &s->sample);
    drive(io, &s->chip_drive);
    drive(io, &s->external_drive);
    drive(io, &s->controller_drive);
    flag(io, &s->retains_data);
    u8(io, &s->retained);
    flag(io, &s->resolution_pending);
    u8(io, &s->resolved_low_dominant);
}

static void state_opcode(StateIo *io, SdnesOpcode *s)
{
    ENUM_FIELD(s->operation, SdnesOperation, OP_LAS);
    ENUM_FIELD(s->addressing, SdnesAddressing, ADDR_INDIRECT_INDEXED_Y);
}

static void state_cpu(StateIo *io, SdnesCpu *s)
{
    u8(io, &s->a);
    u8(io, &s->x);
    u8(io, &s->y);
    u8(io, &s->stack_pointer);
    u8(io, &s->status);
    u16(io, &s->pc);
    ENUM_FIELD(s->cycle, SdnesCpuCycle, CPU_READ_JAM_HELD_ADDRESS);
    state_opcode(io, &s->instruction);
    u8(io, &s->opcode);
    u16(io, &s->bus_address);
    flag(io, &s->bus_read);
    u8(io, &s->bus_write_data);
    u8(io, &s->address_low);
    u8(io, &s->zero_page_pointer);
    u16(io, &s->effective_address);
    u8(io, &s->original_operand);
    flag(io, &s->tentative_indexed_read_held);
    flag(io, &s->previous_nmi_n);
    flag(io, &s->nmi_edge_pending);
    flag(io, &s->irq_level_sampled);
    ENUM_FIELD(s->accepted_interrupt, SdnesCpuInterrupt, CPU_INTERRUPT_NMI);
    ENUM_FIELD(s->interrupt_entry_source, SdnesCpuInterrupt, CPU_INTERRUPT_NMI);
    flag(io, &s->interrupt_entry_from_brk);
    u16(io, &s->interrupt_vector_address);
    u8(io, &s->reset_stack_reads_remaining);
}

static void state_dmc(StateIo *io, SdnesDmc *s)
{
    u16(io, &s->sample_start);
    u16(io, &s->sample_length);
    u16(io, &s->reader_address);
    u16(io, &s->bytes_remaining);
    flag(io, &s->interrupt_enabled);
    flag(io, &s->interrupt_requested);
    flag(io, &s->loop);
    u8(io, &s->rate_index);
    u16(io, &s->timer);
    u8(io, &s->sample_buffer);
    flag(io, &s->buffer_full);
    u8(io, &s->shift_register);
    flag(io, &s->silent);
    u8(io, &s->bits_remaining);
    u8(io, &s->level);
    u8(io, &s->direct_level);
    flag(io, &s->direct_level_pending);
    u8(io, &s->load_delay);
    u8(io, &s->stop_delay);
    ENUM_FIELD(s->halt_request, SdnesDmcHalt, DMC_HALT_ABORTED_RELOAD);
    flag(io, &s->stop_reader_at_boundary);
    flag(io, &s->terminal_fetch_in_abort_window);
}

static void state_length_counter(StateIo *io, SdnesLengthCounter *s)
{
    u8(io, &s->count);
    u8(io, &s->pending_reload);
    flag(io, &s->enabled);
    flag(io, &s->halted);
    flag(io, &s->pending_halt);
    flag(io, &s->halt_pending);
    flag(io, &s->decremented);
}

static void state_envelope(StateIo *io, SdnesEnvelope *s)
{
    u8(io, &s->period_or_volume);
    u8(io, &s->divider);
    u8(io, &s->decay);
    flag(io, &s->constant_volume);
    flag(io, &s->restart_pending);
}

static void state_pulse(StateIo *io, SdnesPulse *s)
{
    state_length_counter(io, &s->length);
    state_envelope(io, &s->envelope);
    u16(io, &s->period);
    u16(io, &s->timer);
    u8(io, &s->duty);
    u8(io, &s->duty_position);
    flag(io, &s->sweep_enabled);
    flag(io, &s->sweep_negate);
    u8(io, &s->sweep_shift);
    u8(io, &s->sweep_period);
    u8(io, &s->sweep_divider);
    flag(io, &s->sweep_reload_pending);
}

static void state_triangle(StateIo *io, SdnesTriangle *s)
{
    state_length_counter(io, &s->length);
    u16(io, &s->period);
    u16(io, &s->timer);
    u8(io, &s->linear_reload);
    u8(io, &s->linear_count);
    flag(io, &s->linear_reload_pending);
    u8(io, &s->sequence_position);
}

static void state_noise(StateIo *io, SdnesNoise *s)
{
    state_length_counter(io, &s->length);
    state_envelope(io, &s->envelope);
    u16(io, &s->shift_register);
    u16(io, &s->timer);
    u8(io, &s->period_index);
    flag(io, &s->short_mode);
}

static void state_audio_levels(StateIo *io, SdnesAudioLevels *s)
{
    u8(io, &s->pulse1);
    u8(io, &s->pulse2);
    u8(io, &s->triangle);
    u8(io, &s->noise);
    u8(io, &s->dmc);
}

static void state_apu(StateIo *io, SdnesApu *s)
{
    for (size_t i = 0; i < 2; ++i)
        state_pulse(io, &s->pulse[i]);
    state_triangle(io, &s->triangle);
    state_noise(io, &s->noise);
    state_dmc(io, &s->dmc);
    u16(io, &s->frame_age);
    u8(io, &s->frame_control);
    u8(io, &s->frame_restart_delay);
    u8(io, &s->frame_clock_inhibit);
    flag(io, &s->five_step_mode);
    flag(io, &s->waiting_for_initial_get);
    flag(io, &s->frame_interrupt_status);
    flag(io, &s->frame_interrupt_requested);
    flag(io, &s->clear_frame_status_at_get);
}

static void state_rp2a03(StateIo *io, SdnesRp2a03 *s)
{
    state_cpu(io, &s->cpu);
    state_apu(io, &s->apu);
    ENUM_FIELD(s->bus_owner, SdnesCpuBusOwner, RP2A03_DMC_READ);
    u16(io, &s->external_address);
    flag(io, &s->external_read);
    u32(io, &s->cycle_phase);
    flag(io, &s->cycle_boundary);
    flag(io, &s->get_cycle);
    flag(io, &s->reset_starts_on_get);
    u8(io, &s->internal_data);
    u8(io, &s->controller_outputs);
    u8(io, &s->controller_read_port);
    u8(io, &s->pending_controller_outputs);
    flag(io, &s->controller_outputs_pending);
    u8(io, &s->oam_source_page);
    u16(io, &s->oam_source_offset);
    u8(io, &s->oam_buffer);
    flag(io, &s->oam_buffer_full);
    flag(io, &s->oam_halt_pending);
    flag(io, &s->oam_active);
    ENUM_FIELD(s->dmc_halt_pending, SdnesDmcHalt, DMC_HALT_ABORTED_RELOAD);
    flag(io, &s->dmc_halt_delayed_by_write);
    flag(io, &s->dmc_dummy_read_pending);
    flag(io, &s->dmc_sample_get_pending);
}

static void state_pixel(StateIo *io, SdnesPixel *s)
{
    u8(io, &s->x);
    u8(io, &s->y);
    u8(io, &s->color);
    u8(io, &s->emphasis);
}

static void state_ppu_memory_strobes(StateIo *io, SdnesPpuMemoryStrobes *s)
{
    flag(io, &s->latch_address);
    flag(io, &s->read);
    flag(io, &s->write);
}

static void state_ppu_memory_access(StateIo *io, SdnesPpuMemoryAccess *s)
{
    u16(io, &s->address);
    flag(io, &s->read);
    u8(io, &s->data);
    ENUM_FIELD(s->target, SdnesPpuReadTarget, PPU_READ_DUMMY);
}

static void state_sprite(StateIo *io, SdnesSprite *s)
{
    flag(io, &s->active);
    flag(io, &s->sprite_zero);
    flag(io, &s->counting_x);
    u8(io, &s->x_counter);
    u8(io, &s->attributes);
    u8(io, &s->pattern_low);
    u8(io, &s->pattern_high);
}

static void state_background(StateIo *io, SdnesBackground *s)
{
    u8(io, &s->tile);
    u8(io, &s->attribute_palette);
    u32(io, &s->attribute_shift);
    u8(io, &s->fetched_low);
    u8(io, &s->fetched_high);
    u16(io, &s->pattern_low);
    u16(io, &s->pattern_high);
    u16(io, &s->attribute_low);
    u16(io, &s->attribute_high);
    flag(io, &s->ran_on_previous_dot);
}

static void state_ppu(StateIo *io, SdnesPpu *s)
{
    u32(io, &s->startup_offset);
    u32(io, &s->initial_dot_delay);
    u32(io, &s->dot_phase);
    u32(io, &s->scanline);
    u32(io, &s->dot);
    flag(io, &s->first_dot_boundary);
    flag(io, &s->dot_boundary);
    flag(io, &s->dot_advance_pending);
    flag(io, &s->odd_frame);
    flag(io, &s->register_warmup);
    flag(io, &s->vblank);
    flag(io, &s->suppress_vblank);
    flag(io, &s->sprite_zero_hit);
    flag(io, &s->sprite_overflow);
    flag(io, &s->cpu_visible_sprite_overflow);
    flag(io, &s->rendering_enabled);
    flag(io, &s->pixel_valid);
    state_pixel(io, &s->pixel);
    u8(io, &s->control);
    u8(io, &s->mask);
    bytes(io, s->palette, sizeof s->palette);
    for (size_t i = 0; i < 8; ++i)
        u64(io, &s->io_bit_refresh[i]);
    u64(io, &s->master_transition);
    u8(io, &s->cpu_io_latch);
    u8(io, &s->cpu_read_data);
    flag(io, &s->cpu_access_selected);
    flag(io, &s->cpu_access_read);
    flag(io, &s->control_write_latched);
    u8(io, &s->selected_register);
    u8(io, &s->vram_read_buffer);
    u16(io, &s->v);
    u16(io, &s->t);
    u8(io, &s->fine_x);
    flag(io, &s->second_scroll_write);
    u32(io, &s->address_copy_delay);
    u16(io, &s->address_copy_value);
    flag(io, &s->increment_vram_pending);
    u32(io, &s->vram_read_holdoff);
    flag(io, &s->start_rendering_read_on_close);
    drive(io, &s->horizontal_copy_cpu_d0);
    ENUM_FIELD(s->memory_phase, SdnesPpuMemoryPhase, PPU_MEMORY_DATA);
    u32(io, &s->rendering_read_strobe_dots);
    state_ppu_memory_access(io, &s->current_access);
    state_ppu_memory_access(io, &s->pending_access);
    flag(io, &s->memory_access_pending);
    u16(io, &s->upper_memory_address);
    state_ppu_memory_strobes(io, &s->memory_strobes);
    state_background(io, &s->background);
    bytes(io, s->primary_oam, sizeof s->primary_oam);
    bytes(io, s->secondary_oam, sizeof s->secondary_oam);
    for (size_t i = 0; i < 8; ++i)
        flag(io, &s->secondary_sprite_zero[i]);
    for (size_t i = 0; i < 8; ++i)
        state_sprite(io, &s->sprites[i]);
    u8(io, &s->oam_address);
    u8(io, &s->oam_read_latch);
    u32(io, &s->blanked_secondary_row);
    u32(io, &s->secondary_fetch_address);
    flag(io, &s->secondary_increment_inhibited);
    u8(io, &s->evaluation_start_address);
    u32(io, &s->secondary_write_address);
    u32(io, &s->copy_bytes_remaining);
    flag(io, &s->primary_scan_wrapped);
    u32(io, &s->overflow_copy_remaining);
    flag(io, &s->overflow_candidate_found);
    u32(io, &s->sprite_fetch_slot);
    u8(io, &s->sprite_fetch_y);
    u8(io, &s->sprite_fetch_tile);
    flag(io, &s->sprite_zero_hit_pending);
    flag(io, &s->sprite_countdown_requested);
}

static void state_mmc1(StateIo *io, SdnesMmc1 *s)
{
    u64(io, &s->last_write);
    u16(io, &s->write_address);
    flag(io, &s->write_open);
    u8(io, &s->shift);
    u32(io, &s->shifted_bits);
    u8(io, &s->control);
    u8(io, &s->chr_bank_0);
    u8(io, &s->chr_bank_1);
    u8(io, &s->prg_bank);
    bytes(io, s->ram, sizeof s->ram);
}

static void state_mmc3(StateIo *io, SdnesMmc3 *s)
{
    bytes(io, s->banks, sizeof s->banks);
    u8(io, &s->bank_select);
    u8(io, &s->ram_protect);
    flag(io, &s->horizontal);
    u8(io, &s->irq_latch);
    u8(io, &s->irq_counter);
    flag(io, &s->irq_reload);
    flag(io, &s->irq_enabled);
    flag(io, &s->irq_asserted);
    flag(io, &s->a12);
    u32(io, &s->low_m2_edges);
    flag(io, &s->previous_m2);
    flag(io, &s->cpu_read_driving);
    flag(io, &s->cpu_write_open);
    u16(io, &s->cpu_write_address);
    flag(io, &s->chr_write_open);
    u16(io, &s->chr_write_offset);
    bytes(io, s->ram, sizeof s->ram);
}

static void state_board(StateIo *io, SdnesBoard *s)
{
    u64(io, &s->master_transition);
    state_reset(io, &s->reset);
    state_rp2a03(io, &s->cpu);
    state_ppu(io, &s->ppu);
    state_bus(io, &s->cpu_data);
    state_bus(io, &s->ppu_ad);
    state_ram(io, &s->wram);
    state_ram(io, &s->ciram);
    for (size_t i = 0; i < 2; ++i)
        state_controller(io, &s->controllers[i]);
    if (s->has_mmc3)
        state_mmc3(io, &s->mapper.mmc3);
    else if (s->cartridge_board != SDNES_NROM)
        state_mmc1(io, &s->mapper.mmc1);
    ENUM_FIELD(s->cpu_selection, SdnesCpuMemorySelection, SDNES_CPU_MEMORY_PRG);
    u16(io, &s->ppu_address);
    flag(io, &s->ppu_read_was_active);
    u64(io, &s->ppu_overlap_capture_transition);
}

static void state_audio(StateIo *io, SdnesAudio *s)
{
    state_audio_levels(io, &s->levels);
    real(io, &s->retained_mix);
    real(io, &s->staged_mix);
    flag(io, &s->staged);
    u64(io, &s->sample_floor);
    u32(io, &s->grid_remainder);
    real(io, &s->previous_input);
    real(io, &s->previous_output);
}

static void state_payload(StateIo *io, SdnesState *s)
{
    state_board(io, &s->board);
    state_audio(io, &s->audio);
    state_audio_levels(io, &s->levels);
    flag(io, &s->frame_started);
}

static bool valid_levels(SdnesAudioLevels levels)
{
    return levels.pulse1 <= 15 && levels.pulse2 <= 15 && levels.triangle <= 15 &&
           levels.noise <= 15 && levels.dmc <= 127;
}

/* Check decoded indices, shifts and timing before any values reach the engine.
   ROM wiring and frontend device assignments come from the live board. */
static bool valid_payload(const SdnesState *state)
{
    const SdnesBoard *board = &state->board;
    const SdnesRp2a03 *cpu = &board->cpu;
    const SdnesApu *apu = &cpu->apu;
    const SdnesPpu *ppu = &board->ppu;
    for (size_t channel = 0; channel < 2; ++channel) {
        const SdnesPulse *pulse = &apu->pulse[channel];
        if (pulse->duty > 3 || pulse->duty_position > 7 || pulse->sweep_shift > 7)
            return false;
    }
    if (cpu->cycle_phase >= RP2A03_TRANSITIONS_PER_CYCLE ||
        cpu->controller_read_port > 2 || cpu->oam_source_offset > 256 ||
        apu->triangle.sequence_position > 31 || apu->noise.period_index > 15 ||
        apu->dmc.rate_index > 15 || apu->dmc.bits_remaining == 0 || apu->dmc.bits_remaining > 8 ||
        apu->dmc.level > 127 || apu->dmc.direct_level > 127)
        return false;
    if (ppu->startup_offset != 0 || ppu->initial_dot_delay != 0 ||
        ppu->dot_phase >= PPU_TRANSITIONS_PER_DOT || ppu->dot > PPU_LAST_DOT ||
        ppu->scanline > PPU_PRERENDER_LINE || ppu->pixel.y >= PPU_VISIBLE_LINES ||
        ppu->pixel.color > 63 || ppu->pixel.emphasis > 7 || ppu->fine_x > 7 ||
        ppu->background.attribute_shift > 6 || ppu->selected_register > 7 ||
        ppu->horizontal_copy_cpu_d0 > 1 || ppu->sprite_fetch_slot >= 8 ||
        ppu->secondary_fetch_address >= 32 || ppu->blanked_secondary_row >= 32 ||
        ppu->secondary_write_address > 32)
        return false;
    for (size_t entry = 0; entry < sizeof ppu->palette; ++entry) {
        if (ppu->palette[entry] > 63)
            return false;
    }
    if (board->wram.write_address >= SDNES_RAM_CAPACITY ||
        board->ciram.write_address >= SDNES_RAM_CAPACITY)
        return false;
    if (board->has_mmc3) {
        const SdnesMmc3 *mapper = &board->mapper.mmc3;
        if (mapper->chr_write_offset >= SDNES_MMC3_RAM_SIZE || mapper->low_m2_edges > 3)
            return false;
    } else if (board->cartridge_board != SDNES_NROM && board->mapper.mmc1.shifted_bits > 4) {
        return false;
    }
    /* A valid sample grid is close to the most recently completed settlement. */
    uint64_t now = board->master_transition;
    uint64_t next = state->audio.sample_floor;
    return now <= UINT64_MAX - UINT64_C(1000000) && ppu->master_transition == now &&
           next >= now && next - now < 1000 &&
           state->audio.grid_remainder < SDNES_SAMPLE_RATE * SDNES_MASTER_TRANSITIONS_DENOMINATOR &&
           valid_levels(state->audio.levels) && valid_levels(state->levels);
}

uint64_t sdnes_state_fingerprint(const void *data, size_t size)
{
    const uint8_t *input = data;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ input[i]) * UINT64_C(1099511628211);
    return hash;
}

bool sdnes_state_write(const SdnesState *state, uint64_t rom, void *data, size_t size)
{
    if (data == NULL || size < SDNES_STATE_SIZE)
        return false;
    SdnesState snapshot = *state;
    if (!valid_payload(&snapshot))
        return false;
    memset(data, 0, SDNES_STATE_SIZE);
    memcpy(data, state_magic, sizeof state_magic);
    StateIo io = {.output = data, .position = STATE_HEADER_SIZE};
    state_payload(&io, &snapshot);
    if (io.invalid)
        return false;
    io.position = sizeof state_magic;
    u64(&io, &rom);
    uint64_t checksum = sdnes_state_fingerprint(io.output + STATE_HEADER_SIZE,
                                                SDNES_STATE_SIZE - STATE_HEADER_SIZE);
    u64(&io, &checksum);
    return true;
}

bool sdnes_state_read(SdnesState *state, uint64_t rom, const void *data, size_t size)
{
    if (data == NULL || size != SDNES_STATE_SIZE || memcmp(data, state_magic, sizeof state_magic) != 0)
        return false;
    StateIo io = {.input = data, .position = sizeof state_magic};
    uint64_t saved_rom = 0;
    uint64_t checksum = 0;
    u64(&io, &saved_rom);
    u64(&io, &checksum);
    if (saved_rom != rom || checksum != sdnes_state_fingerprint(io.input + STATE_HEADER_SIZE,
                                                                size - STATE_HEADER_SIZE))
        return false;

    /* Decode into a temporary copy so errors leave the running game intact. */
    SdnesState restored = *state;
    state_payload(&io, &restored);
    if (io.invalid || !valid_payload(&restored))
        return false;
    restored.board.fault = (SdnesBoardFault){0};
    *state = restored;
    return true;
}
