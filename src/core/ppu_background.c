#include "ppu_pipeline.h"

static bool background_tile_dot(unsigned int dot)
{
    return (dot >= 1 && dot <= 256) || (dot >= 321 && dot <= 336);
}

bool sdnes_ppu_coarse_x_dot(const SdnesPpu *ppu)
{
    return background_tile_dot(ppu->dot) && (ppu->dot & 7u) == 0;
}

void sdnes_ppu_clock_background(SdnesPpu *ppu, bool rendering_was_enabled)
{
    SdnesBackground *bg = &ppu->background;
    bool previously_ran = bg->ran_on_previous_dot;
    bg->ran_on_previous_dot = rendering_was_enabled &&
        (ppu->scanline < PPU_VISIBLE_LINES || ppu->scanline == PPU_PRERENDER_LINE);
    if (!bg->ran_on_previous_dot)
        return;

    unsigned int dot = ppu->dot;
    if ((dot >= 2 && dot <= 257) || (dot >= 322 && dot <= 337)) {
        bg->pattern_low = (uint16_t)((unsigned int)bg->pattern_low << 1);
        /* A rendering toggle can skip a reload, exposing the serial 1 on
           the high plane before a fetched tile replaces it. */
        bg->pattern_high = (uint16_t)(((unsigned int)bg->pattern_high << 1) | 1u);
        bg->attribute_low = (uint16_t)((unsigned int)bg->attribute_low << 1);
        bg->attribute_high = (uint16_t)((unsigned int)bg->attribute_high << 1);
    }

    if (previously_ran && ((dot >= 9 && dot <= 257 && (dot & 7u) == 1u) ||
                           dot == 329 || dot == 337)) {
        uint8_t attribute_low = (bg->attribute_palette & 1u) != 0 ? UINT8_MAX : 0;
        uint8_t attribute_high = (bg->attribute_palette & 2u) != 0 ? UINT8_MAX : 0;
        bg->pattern_low = (bg->pattern_low & 0xff00u) | bg->fetched_low;
        bg->pattern_high = (bg->pattern_high & 0xff00u) | bg->fetched_high;
        bg->attribute_low = (bg->attribute_low & 0xff00u) | attribute_low;
        bg->attribute_high = (bg->attribute_high & 0xff00u) | attribute_high;
    }
}

uint16_t sdnes_ppu_nametable_address(const SdnesPpu *ppu)
{
    return (uint16_t)(0x2000u | (ppu->v & 0x0fffu));
}

static uint16_t attribute_address(SdnesPpu *ppu)
{
    unsigned int v = ppu->v;
    ppu->background.attribute_shift = ((v >> 4) & 4u) | (v & 2u);
    return (uint16_t)(0x23c0u | (v & 0x0c00u) | ((v >> 4) & 0x0038u) | ((v >> 2) & 7u));
}

uint16_t sdnes_ppu_background_pattern_address(const SdnesPpu *ppu)
{
    unsigned int table = (ppu->control & 0x10u) != 0 ? 0x1000u : 0u;
    unsigned int fine_y = (ppu->v >> 12) & 7u;
    return (uint16_t)(table + ppu->background.tile * 16u + fine_y);
}

bool sdnes_ppu_rendering_fetch(SdnesPpu *ppu, uint16_t nametable_before_scroll,
                               SdnesPpuMemoryAccess *access)
{
    if (!sdnes_ppu_rendering_addressing(ppu))
        return false;

    unsigned int dot = ppu->dot;
    uint16_t address;
    SdnesPpuReadTarget target;
    if (background_tile_dot(dot)) {
        switch (dot & 7u) {
        case 1:
            address = sdnes_ppu_nametable_address(ppu);
            target = PPU_READ_NAMETABLE;
            break;
        case 3:
            address = attribute_address(ppu);
            target = PPU_READ_ATTRIBUTE;
            break;
        case 5:
            address = sdnes_ppu_background_pattern_address(ppu);
            target = PPU_READ_PATTERN_LOW;
            break;
        case 7:
            address = (uint16_t)(sdnes_ppu_background_pattern_address(ppu) + 8u);
            target = PPU_READ_PATTERN_HIGH;
            break;
        default:
            return false;
        }
    } else if (dot >= 258 && dot <= 320) {
        return sdnes_ppu_sprite_fetch(ppu, access);
    } else if (dot == 257 || dot == 337 || dot == 339) {
        address = dot == 257 ? nametable_before_scroll : sdnes_ppu_nametable_address(ppu);
        target = PPU_READ_DUMMY;
    } else {
        return false;
    }
    *access = (SdnesPpuMemoryAccess){.address = address, .read = true, .target = target};
    return true;
}

void sdnes_ppu_latch_memory_read(SdnesPpu *ppu, SdnesPpuReadTarget target, uint8_t data)
{
    SdnesBackground *bg = &ppu->background;
    switch (target) {
    case PPU_READ_CPU_BUFFER: ppu->vram_read_buffer = data; break;
    case PPU_READ_NAMETABLE: bg->tile = data; break;
    case PPU_READ_ATTRIBUTE: bg->attribute_palette = (data >> bg->attribute_shift) & 3u; break;
    case PPU_READ_PATTERN_LOW: bg->fetched_low = data; break;
    case PPU_READ_PATTERN_HIGH: bg->fetched_high = data; break;
    case PPU_READ_SPRITE_LOW: ppu->sprites[ppu->sprite_fetch_slot].pattern_low = data; break;
    case PPU_READ_SPRITE_HIGH: ppu->sprites[ppu->sprite_fetch_slot].pattern_high = data; break;
    case PPU_READ_DUMMY: break;
    }
}

static uint8_t background_pixel(const SdnesPpu *ppu, uint8_t x)
{
    if (!ppu->rendering_enabled || (ppu->mask & 8u) == 0 || (x < 8 && (ppu->mask & 2u) == 0))
        return 0;
    const SdnesBackground *bg = &ppu->background;
    unsigned int bit = 0x8000u >> ppu->fine_x;
    unsigned int pattern = ((bg->pattern_low & bit) != 0 ? 1u : 0u) |
                           ((bg->pattern_high & bit) != 0 ? 2u : 0u);
    if (pattern == 0)
        return 0;
    unsigned int palette = ((bg->attribute_low & bit) != 0 ? 4u : 0u) |
                           ((bg->attribute_high & bit) != 0 ? 8u : 0u);
    return (uint8_t)(palette | pattern);
}

void sdnes_ppu_select_pixel(SdnesPpu *ppu)
{
    if (!sdnes_ppu_visible_dot(ppu))
        return;
    uint8_t x = (uint8_t)(ppu->dot - 1u);
    uint8_t selected = sdnes_ppu_compose_sprite(ppu, x, background_pixel(ppu, x));
    uint16_t address = ppu->v & PPU_ADDRESS_MASK;
    if (ppu->rendering_enabled || address < 0x3f00)
        address = (uint16_t)(0x3f00u | selected);
    ppu->pixel = (SdnesPixel){
        .x = x, .y = (uint8_t)ppu->scanline, .color = sdnes_ppu_read_palette(ppu, address),
        .emphasis = ppu->mask >> 5
    };
    ppu->pixel_valid = true;
}
