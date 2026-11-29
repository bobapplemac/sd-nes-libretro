#include "ppu_pipeline.h"

enum { IO_DECAY_TRANSITIONS = 2858944, SPRITE_STATUS_MASK = 0x60 };

uint8_t sdnes_ppu_read_io_latch(const SdnesPpu *ppu)
{
    unsigned int visible = ppu->cpu_io_latch;
    for (unsigned int bit = 0; bit < 8; ++bit) {
        if (ppu->master_transition - ppu->io_bit_refresh[bit] >= IO_DECAY_TRANSITIONS)
            visible &= ~(1u << bit);
    }
    return (uint8_t)visible;
}

static void refresh_io_latch(SdnesPpu *ppu, uint8_t data, unsigned int mask)
{
    ppu->cpu_io_latch = (uint8_t)((ppu->cpu_io_latch & ~mask) | (data & mask));
    for (unsigned int bit = 0; bit < 8; ++bit) {
        if ((mask & (1u << bit)) != 0)
            ppu->io_bit_refresh[bit] = ppu->master_transition;
    }
}

static uint8_t latch_read_bits(SdnesPpu *ppu, uint8_t data, unsigned int mask)
{
    uint8_t result = (uint8_t)((sdnes_ppu_read_io_latch(ppu) & ~mask) | (data & mask));
    refresh_io_latch(ppu, data, mask);
    return result;
}

static unsigned int palette_index(uint16_t address)
{
    unsigned int index = address & 0x1fu;
    return (index & 0x13u) == 0x10u ? index & 0x0fu : index;
}

uint8_t sdnes_ppu_read_palette(const SdnesPpu *ppu, uint16_t address)
{
    uint8_t color = ppu->palette[palette_index(address)];
    return (ppu->mask & 1u) != 0 ? (uint8_t)(color & 0x30u) : color;
}

static uint16_t cpu_memory_address(const SdnesPpu *ppu)
{
    if (sdnes_ppu_rendering_addressing(ppu) && ppu->memory_phase != PPU_MEMORY_IDLE)
        return ppu->current_access.address;
    return ppu->v & PPU_ADDRESS_MASK;
}

static void queue_cpu_access(SdnesPpu *ppu, uint16_t address, bool read, uint8_t data)
{
    ppu->pending_access = (SdnesPpuMemoryAccess){
        .address = address, .read = read, .data = data, .target = PPU_READ_CPU_BUFFER
    };
    ppu->memory_access_pending = true;
}

static uint8_t read_vram_data(SdnesPpu *ppu)
{
    if (ppu->vram_read_holdoff > 0)
        return sdnes_ppu_read_io_latch(ppu);

    uint16_t address = cpu_memory_address(ppu);
    bool palette = address >= 0x3f00;
    uint8_t data = palette ? sdnes_ppu_read_palette(ppu, address) : ppu->vram_read_buffer;
    uint16_t refill_address = palette ? (uint16_t)(address - 0x1000u) : address;
    if (sdnes_ppu_rendering_addressing(ppu)) {
        ppu->start_rendering_read_on_close = true;
    } else {
        queue_cpu_access(ppu, refill_address, true, 0);
        ppu->increment_vram_pending = true;
    }
    ppu->vram_read_holdoff = 6;
    return latch_read_bits(ppu, data, palette ? 0x3fu : UINT8_MAX);
}

static uint8_t sprite_status(const SdnesPpu *ppu)
{
    return (uint8_t)((ppu->sprite_zero_hit ? 0x40 : 0) |
                     (ppu->cpu_visible_sprite_overflow ? 0x20 : 0));
}

static uint8_t read_cpu_register(SdnesPpu *ppu, uint8_t reg)
{
    switch (reg) {
    case 2: {
        uint8_t status = (ppu->vblank ? 0x80u : 0u) | sprite_status(ppu);
        if ((ppu->scanline == PPU_VBLANK_START_LINE && ppu->dot == 0) ||
            (ppu->dot_advance_pending && ppu->scanline == PPU_VBLANK_START_LINE - 1 &&
             ppu->dot == PPU_LAST_DOT))
            ppu->suppress_vblank = true;
        ppu->vblank = false;
        ppu->second_scroll_write = false;
        return latch_read_bits(ppu, status, 0xe0);
    }
    case 4: {
        uint8_t data = sdnes_ppu_rendering_addressing(ppu) ?
            ppu->oam_read_latch : ppu->primary_oam[ppu->oam_address];
        return latch_read_bits(ppu, data, UINT8_MAX);
    }
    case 7:
        return read_vram_data(ppu);
    default:
        return sdnes_ppu_read_io_latch(ppu);
    }
}

static void write_oam(SdnesPpu *ppu, uint8_t data)
{
    if (sdnes_ppu_rendering_addressing(ppu)) {
        /* A rendering write clocks the sprite index and clears the byte index. */
        ppu->oam_address = (uint8_t)((ppu->oam_address + 4u) & 0xfcu);
        return;
    }
    uint8_t address = ppu->oam_address;
    /* Attribute bits 2-4 have no storage. */
    ppu->primary_oam[address] = (address & 3u) == 2u ? (uint8_t)(data & 0xe3u) : data;
    ppu->oam_address = (uint8_t)(address + 1u);
}

static void write_scroll(SdnesPpu *ppu, uint8_t data)
{
    if (!ppu->second_scroll_write) {
        ppu->t = (uint16_t)((ppu->t & 0x7fe0u) | (data >> 3));
        ppu->fine_x = data & 7u;
    } else {
        ppu->t = (uint16_t)((ppu->t & 0x0c1fu) | ((data & 0xf8u) << 2) |
                           ((data & 7u) << 12));
    }
    ppu->second_scroll_write = !ppu->second_scroll_write;
}

static void write_address(SdnesPpu *ppu, uint8_t data)
{
    if (!ppu->second_scroll_write) {
        ppu->t = (uint16_t)((ppu->t & 0x00ffu) | ((data & 0x3fu) << 8));
    } else {
        ppu->t = (uint16_t)((ppu->t & 0x7f00u) | data);
        ppu->address_copy_value = ppu->t;
        ppu->address_copy_delay = ppu->dot_advance_pending ? 4u : 3u;
    }
    ppu->second_scroll_write = !ppu->second_scroll_write;
}

static void write_cpu_register(SdnesPpu *ppu, uint8_t reg, uint8_t data)
{
    refresh_io_latch(ppu, data, UINT8_MAX);
    if (!ppu->register_warmup && (reg == 0 || reg == 1 || reg == 5 || reg == 6))
        return;

    switch (reg) {
    case 0:
        ppu->control = data;
        ppu->t = (uint16_t)((ppu->t & 0x73ffu) | ((data & 3u) << 10));
        break;
    case 1: ppu->mask = data; break;
    case 3: ppu->oam_address = data; break;
    case 4: write_oam(ppu, data); break;
    case 5: write_scroll(ppu, data); break;
    case 6: write_address(ppu, data); break;
    case 7: {
        uint16_t address = cpu_memory_address(ppu);
        if (address >= 0x3f00)
            ppu->palette[palette_index(address)] = data & 0x3fu;
        else
            queue_cpu_access(ppu, address, false, data);
        ppu->increment_vram_pending = true;
        break;
    }
    }
}

SdnesPpuCpuPort sdnes_ppu_settle_cpu_port(SdnesPpu *ppu, bool selected, uint16_t address,
                                       bool read, bool reset_released, SdnesBusSample previous_data)
{
    SdnesPpuCpuPort port = {.data_drive = SDNES_BUS_RELEASED};
    selected = selected && reset_released;
    if (ppu->cpu_access_selected && !selected) {
        if (ppu->cpu_access_read && ppu->start_rendering_read_on_close) {
            ppu->start_rendering_read_on_close = false;
            if (reset_released) {
                ppu->rendering_read_strobe_dots = ppu->dot_advance_pending ? 6u : 5u;
                port.restarted_rendering_read = true;
            }
        }
        if (!ppu->cpu_access_read && reset_released) {
            /* Close on the previous settled bus value. Control latched earlier. */
            if (previous_data.known != UINT8_MAX) {
                port.undefined_write = true;
                return port;
            }
            if (ppu->selected_register != 0)
                write_cpu_register(ppu, ppu->selected_register, previous_data.value);
        }
    }
    if (!ppu->cpu_access_selected && selected) {
        ppu->selected_register = address & 7u;
        ppu->control_write_latched = false;
        ppu->cpu_access_read = read;
        if (read)
            ppu->cpu_read_data = read_cpu_register(ppu, ppu->selected_register);
    }
    ppu->cpu_access_selected = selected;
    if (selected && ppu->cpu_access_read)
        port.data_drive = ppu->cpu_read_data;
    return port;
}

void sdnes_ppu_latch_control_write(SdnesPpu *ppu, bool reset_released, SdnesBusSample data)
{
    if (reset_released && ppu->cpu_access_selected && !ppu->cpu_access_read &&
        ppu->selected_register == 0 && !ppu->control_write_latched &&
        data.driven == UINT8_MAX && data.known == UINT8_MAX) {
        ppu->control_write_latched = true;
        write_cpu_register(ppu, 0, data.value);
    }
}

int sdnes_ppu_refresh_sprite_status(SdnesPpu *ppu)
{
    if (!ppu->cpu_access_selected || !ppu->cpu_access_read || ppu->selected_register != 2)
        return SDNES_BUS_RELEASED;

    /* Only the sprite bits continue to track the raster during a selected read. */
    uint8_t live_status = (ppu->cpu_read_data & 0x9fu) | sprite_status(ppu);
    if (live_status == ppu->cpu_read_data)
        return SDNES_BUS_RELEASED;
    ppu->cpu_read_data = live_status;
    refresh_io_latch(ppu, live_status, SPRITE_STATUS_MASK);
    return live_status;
}

void sdnes_ppu_reset_ports(SdnesPpu *ppu)
{
    ppu->control = 0;
    ppu->mask = 0;
    ppu->t = 0;
    ppu->fine_x = 0;
    ppu->second_scroll_write = false;
    ppu->vram_read_buffer = 0;
    ppu->cpu_io_latch = 0;
    ppu->cpu_access_selected = false;
    ppu->address_copy_delay = 0;
    ppu->increment_vram_pending = false;
    ppu->vram_read_holdoff = 0;
    ppu->start_rendering_read_on_close = false;
    ppu->rendering_read_strobe_dots = 0;
    ppu->memory_access_pending = false;
    ppu->memory_phase = PPU_MEMORY_IDLE;
}

SdnesPpuSample sdnes_ppu_sample_memory(SdnesPpu *ppu, SdnesBusSample data)
{
    if (ppu->rendering_read_strobe_dots == 1 && !ppu->memory_strobes.write) {
        if (data.known != UINT8_MAX)
            return PPU_SAMPLE_UNDEFINED_REFILL;
        ppu->vram_read_buffer = data.value;
    }
    SdnesPpuMemoryAccess access = ppu->current_access;
    if (ppu->memory_phase != PPU_MEMORY_DATA || !access.read)
        return PPU_SAMPLE_OK;
    if (data.known != UINT8_MAX)
        return PPU_SAMPLE_UNDEFINED_MEMORY_READ;

    sdnes_ppu_latch_memory_read(ppu, access.target, data.value);
    if (sdnes_ppu_rendering_addressing(ppu) && ppu->memory_access_pending &&
        ppu->pending_access.read && ppu->pending_access.address == access.address &&
        access.target != PPU_READ_CPU_BUFFER) {
        ppu->vram_read_buffer = data.value;
        ppu->memory_access_pending = false;
    }
    return PPU_SAMPLE_OK;
}

void sdnes_ppu_advance_memory(SdnesPpu *ppu, uint16_t nametable_before_scroll)
{
    bool rendering = sdnes_ppu_rendering_addressing(ppu);
    if (ppu->memory_phase == PPU_MEMORY_ADDRESS) {
        SdnesPpuMemoryAccess *access = &ppu->current_access;
        if (rendering && ppu->memory_access_pending && !ppu->pending_access.read &&
            ppu->pending_access.address == access->address && access->target != PPU_READ_CPU_BUFFER) {
            /* A rendering write uses the address byte already on the AD path. */
            access->read = false;
            access->data = (uint8_t)access->address;
            ppu->memory_access_pending = false;
        }
        ppu->memory_phase = PPU_MEMORY_DATA;
    } else if (ppu->memory_access_pending) {
        ppu->current_access = ppu->pending_access;
        if (rendering && !ppu->current_access.read)
            ppu->current_access.data = (uint8_t)ppu->current_access.address;
        ppu->memory_access_pending = false;
        ppu->memory_phase = PPU_MEMORY_ADDRESS;
    } else if (sdnes_ppu_rendering_fetch(ppu, nametable_before_scroll, &ppu->current_access)) {
        ppu->memory_phase = PPU_MEMORY_ADDRESS;
    } else {
        ppu->memory_phase = PPU_MEMORY_IDLE;
    }
}

int sdnes_ppu_publish_memory(SdnesPpu *ppu)
{
    bool cpu_ale = ppu->rendering_read_strobe_dots == 3;
    bool cpu_read = ppu->rendering_read_strobe_dots == 1;
    SdnesPpuMemoryPhase phase = ppu->memory_phase;
    SdnesPpuMemoryAccess access = ppu->current_access;
    bool latch = phase == PPU_MEMORY_ADDRESS || (cpu_ale && (phase != PPU_MEMORY_DATA || access.read));
    bool write = phase == PPU_MEMORY_DATA && !access.read;
    bool read = !write && (cpu_read || phase == PPU_MEMORY_DATA);
    ppu->memory_strobes = (SdnesPpuMemoryStrobes){.latch_address = latch, .read = read, .write = write};

    if (phase != PPU_MEMORY_IDLE)
        ppu->upper_memory_address = access.address & 0x3f00u;
    else if (cpu_ale || cpu_read || !sdnes_ppu_rendering_addressing(ppu))
        ppu->upper_memory_address = ppu->v & 0x3f00u;
    else if (ppu->scanline < PPU_VISIBLE_LINES && ppu->dot == 0)
        /* At visible dot 0 the pattern address appears without a read strobe. */
        ppu->upper_memory_address = sdnes_ppu_background_pattern_address(ppu) & 0x3f00u;

    if (latch && !read)
        return (uint8_t)(phase == PPU_MEMORY_IDLE ? ppu->v : access.address);
    return write ? access.data : SDNES_BUS_RELEASED;
}

static void increment_x(SdnesPpu *ppu)
{
    if ((ppu->v & 0x001fu) == 31u)
        ppu->v = (uint16_t)((ppu->v & 0x7fe0u) ^ 0x0400u);
    else
        ++ppu->v;
}

static void increment_y(SdnesPpu *ppu)
{
    if ((ppu->v & 0x7000u) != 0x7000u) {
        ppu->v += 0x1000u;
        return;
    }
    unsigned int coarse_y = (ppu->v >> 5) & 31u;
    ppu->v &= 0x0fffu;
    if (coarse_y == 29) {
        coarse_y = 0;
        ppu->v ^= 0x0800u;
    } else {
        coarse_y = (coarse_y + 1u) & 31u;
    }
    ppu->v = (uint16_t)((ppu->v & 0x0c1fu) | (coarse_y << 5));
}

static void clock_rendering_scroll(SdnesPpu *ppu, bool cpu_increment, bool terminal_y_clock)
{
    if (cpu_increment || sdnes_ppu_coarse_x_dot(ppu))
        increment_x(ppu);
    if (cpu_increment || terminal_y_clock)
        increment_y(ppu);

    if (ppu->dot == 257) {
        unsigned int horizontal = ppu->t & PPU_HORIZONTAL_SCROLL_MASK;
        if (ppu->horizontal_copy_cpu_d0 != SDNES_BUS_RELEASED)
            horizontal = (horizontal & 0x1fu) | ((unsigned int)ppu->horizontal_copy_cpu_d0 << 10);
        ppu->v = (uint16_t)((ppu->v & 0x7be0u) | horizontal);
    }
    if (ppu->scanline == PPU_PRERENDER_LINE && ppu->dot >= 280 && ppu->dot <= 304)
        ppu->v = (ppu->v & PPU_HORIZONTAL_SCROLL_MASK) | (ppu->t & 0x7be0u);
}

void sdnes_ppu_clock_scroll(SdnesPpu *ppu, bool rendering_was_enabled)
{
    bool cpu_increment = ppu->increment_vram_pending;
    ppu->increment_vram_pending = false;
    bool rendering = sdnes_ppu_rendering_addressing(ppu);
    /* The terminal Y strobe uses the preceding dot's render gate. */
    bool terminal_y_clock = rendering_was_enabled && ppu->dot == 256 &&
        (ppu->scanline < PPU_VISIBLE_LINES || ppu->scanline == PPU_PRERENDER_LINE);
    if (rendering) {
        clock_rendering_scroll(ppu, cpu_increment, terminal_y_clock);
    } else {
        if (terminal_y_clock)
            increment_y(ppu);
        if (cpu_increment) {
            unsigned int increment = (ppu->control & 4u) != 0 ? 32u : 1u;
            ppu->v = (uint16_t)((ppu->v + increment) & 0x7fffu);
        }
    }

    if (ppu->address_copy_delay > 0 && --ppu->address_copy_delay == 0) {
        /* Related scroll loads may reach the same address latch on this dot. */
        uint16_t value = ppu->address_copy_value;
        if (rendering && ppu->dot == 257)
            ppu->v &= value;
        else if (rendering && sdnes_ppu_coarse_x_dot(ppu))
            ppu->v = (value & 0x7be0u) | (ppu->v & value & PPU_HORIZONTAL_SCROLL_MASK);
        else
            ppu->v = value;
        ppu->t = ppu->v;
    }
    if (ppu->vram_read_holdoff > 0)
        --ppu->vram_read_holdoff;
}
