#include "ppu_pipeline.h"

#include <limits.h>

bool sdnes_ppu_power(SdnesPpu *ppu, unsigned int startup_offset)
{
    if (startup_offset > 6 || (startup_offset & 1u) != 0)
        return false;
    *ppu = (SdnesPpu){.startup_offset = startup_offset, .horizontal_copy_cpu_d0 = SDNES_BUS_RELEASED};
    sdnes_ppu_reset_sprites(ppu);
    return true;
}

bool sdnes_ppu_nmi_n(const SdnesPpu *ppu, bool reset_released)
{
    return !(reset_released && ppu->vblank && (ppu->control & 0x80u) != 0);
}

unsigned int sdnes_ppu_next_dot(const SdnesPpu *ppu, bool reset_released)
{
    if (!reset_released)
        return UINT_MAX;
    if (ppu->initial_dot_delay > 0)
        return ppu->initial_dot_delay;
    return PPU_TRANSITIONS_PER_DOT - ppu->dot_phase;
}

bool sdnes_ppu_rendering_addressing(const SdnesPpu *ppu)
{
    return ppu->rendering_enabled &&
           (ppu->scanline < PPU_VISIBLE_LINES || ppu->scanline == PPU_PRERENDER_LINE);
}

bool sdnes_ppu_visible_dot(const SdnesPpu *ppu)
{
    return ppu->scanline < PPU_VISIBLE_LINES && ppu->dot >= 1 && ppu->dot <= 256;
}

void sdnes_ppu_apply_reset(SdnesPpu *ppu, bool released)
{
    if (released) {
        ppu->initial_dot_delay = ppu->startup_offset;
        /* With zero offset the release edge establishes raster 0:0. */
        ppu->dot_boundary = ppu->startup_offset == 0;
        return;
    }

    ppu->scanline = 0;
    ppu->dot = 0;
    ppu->dot_phase = 0;
    ppu->dot_advance_pending = false;
    ppu->odd_frame = false;
    ppu->register_warmup = false;
    ppu->sprite_zero_hit = false;
    ppu->sprite_overflow = false;
    ppu->cpu_visible_sprite_overflow = false;
    ppu->rendering_enabled = false;
    ppu->suppress_vblank = false;
    sdnes_ppu_reset_ports(ppu);
    ppu->background = (SdnesBackground){0};
    ppu->pixel_valid = false;
    sdnes_ppu_reset_sprites(ppu);
}

SdnesPpuSample sdnes_ppu_clock(SdnesPpu *ppu, unsigned int transitions, bool reset_released,
                              SdnesBusSample previous_cpu_data, SdnesBusSample previous_memory_data)
{
    ppu->pixel_valid = false;
    ppu->dot_boundary = false;
    ppu->first_dot_boundary = false;
    if (!reset_released)
        return PPU_SAMPLE_OK;
    if (ppu->initial_dot_delay > 0) {
        ppu->initial_dot_delay -= transitions;
        ppu->first_dot_boundary = ppu->initial_dot_delay == 0;
        ppu->dot_boundary = ppu->first_dot_boundary;
    } else {
        ppu->dot_phase = (ppu->dot_phase + transitions) % PPU_TRANSITIONS_PER_DOT;
        ppu->dot_boundary = ppu->dot_phase == 0;
    }
    ppu->dot_advance_pending = ppu->dot_boundary;
    if (!ppu->dot_advance_pending)
        return PPU_SAMPLE_OK;

    /* A simultaneous raster copy and CPU write drive sample the old CPU D0. */
    ppu->horizontal_copy_cpu_d0 = SDNES_BUS_RELEASED;
    if (ppu->scanline < PPU_VISIBLE_LINES && ppu->dot == 256 &&
        ppu->cpu_access_selected && !ppu->cpu_access_read && ppu->selected_register == 0 &&
        previous_cpu_data.driven == 0 && (previous_cpu_data.known & 1u) != 0)
        ppu->horizontal_copy_cpu_d0 = previous_cpu_data.value & 1u;
    return sdnes_ppu_sample_memory(ppu, previous_memory_data);
}

static void advance_raster(SdnesPpu *ppu)
{
    bool shorten = ppu->scanline == PPU_PRERENDER_LINE && ppu->dot == PPU_LAST_DOT - 1 &&
                   ppu->odd_frame && ppu->rendering_enabled;
    if (ppu->dot == PPU_LAST_DOT || shorten) {
        ppu->dot = 0;
        if (ppu->scanline == PPU_PRERENDER_LINE) {
            ppu->scanline = 0;
            ppu->odd_frame = !ppu->odd_frame;
        } else {
            ++ppu->scanline;
        }
    } else {
        ++ppu->dot;
    }
}

int sdnes_ppu_advance_dot(SdnesPpu *ppu)
{
    if (!ppu->dot_advance_pending)
        return SDNES_BUS_RELEASED;
    ppu->dot_advance_pending = false;
    if (!ppu->first_dot_boundary)
        advance_raster(ppu);
    if (ppu->sprite_zero_hit_pending) {
        /* The sprite-zero comparison reaches the status latch one dot later. */
        ppu->sprite_zero_hit = true;
        ppu->sprite_zero_hit_pending = false;
    }
    if (ppu->scanline == PPU_VBLANK_START_LINE && ppu->dot == 1) {
        if (!ppu->suppress_vblank)
            ppu->vblank = true;
        ppu->suppress_vblank = false;
    } else if (ppu->scanline == PPU_PRERENDER_LINE && ppu->dot == 1) {
        ppu->vblank = false;
        ppu->sprite_zero_hit = false;
        ppu->sprite_overflow = false;
        ppu->register_warmup = true;
    }

    ppu->cpu_visible_sprite_overflow = ppu->sprite_overflow;
    bool rendering_was_enabled = ppu->rendering_enabled;
    ppu->rendering_enabled = (ppu->mask & 0x18u) != 0;
    sdnes_ppu_clock_oam_handoff(ppu, rendering_was_enabled);
    if (ppu->rendering_read_strobe_dots > 0)
        --ppu->rendering_read_strobe_dots;
    /* The sprite dummy fetch at dot 257 uses v from before horizontal reload. */
    uint16_t nametable_before_scroll = sdnes_ppu_nametable_address(ppu);
    sdnes_ppu_clock_scroll(ppu, rendering_was_enabled);
    sdnes_ppu_clock_background(ppu, rendering_was_enabled);
    sdnes_ppu_clock_sprite_fetch_address(ppu, rendering_was_enabled);
    sdnes_ppu_clock_sprite_evaluation(ppu, rendering_was_enabled);
    sdnes_ppu_finish_oam_dot(ppu, rendering_was_enabled);
    sdnes_ppu_select_pixel(ppu);
    sdnes_ppu_clock_sprite_output(ppu);
    sdnes_ppu_advance_memory(ppu, nametable_before_scroll);
    if (ppu->rendering_read_strobe_dots == 1)
        ppu->increment_vram_pending = true;
    return sdnes_ppu_refresh_sprite_status(ppu);
}
