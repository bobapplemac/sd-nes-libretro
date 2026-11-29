#include "ppu_pipeline.h"

#include <string.h>

static int sprite_height(const SdnesPpu *ppu)
{
    return (ppu->control & 0x20u) == 0 ? 8 : 16;
}

void sdnes_ppu_clock_oam_handoff(SdnesPpu *ppu, bool rendering_was_enabled)
{
    unsigned int dot = ppu->dot;
    if (rendering_was_enabled && !ppu->rendering_enabled) {
        if (ppu->scanline < PPU_VISIBLE_LINES) {
            if (dot >= 1 && dot <= 64)
                ppu->blanked_secondary_row = (dot - 1u) / 2u;
            else if (dot >= 66 && dot <= 256)
                ppu->blanked_secondary_row = ppu->secondary_write_address & 0x1fu;
            else if (dot >= 257 && dot <= 340)
                ppu->blanked_secondary_row = ppu->secondary_fetch_address;
            else
                ppu->blanked_secondary_row = 0;
        } else if (ppu->scanline == PPU_PRERENDER_LINE && dot >= 257 && dot <= 340) {
            ppu->blanked_secondary_row = ppu->secondary_fetch_address;
        }
    }

    if (sdnes_ppu_rendering_addressing(ppu) && ppu->scanline == PPU_PRERENDER_LINE && dot == 0) {
        /* Automatic pre-render activation switches address sources during OAM access. */
        unsigned int source_row = ppu->oam_address >> 3;
        unsigned int destination_row = ppu->blanked_secondary_row;
        memmove(ppu->primary_oam + destination_row * 8u, ppu->primary_oam + source_row * 8u, 8);
        ppu->secondary_oam[destination_row] = ppu->secondary_oam[source_row];
    }
}

static void begin_evaluation(SdnesPpu *ppu)
{
    ppu->evaluation_start_address = ppu->oam_address;
    ppu->secondary_write_address = 0;
    ppu->copy_bytes_remaining = 0;
    ppu->primary_scan_wrapped = false;
    ppu->overflow_copy_remaining = 0;
    ppu->overflow_candidate_found = false;
    memset(ppu->secondary_sprite_zero, 0, sizeof ppu->secondary_sprite_zero);
}

static bool sprite_in_range(const SdnesPpu *ppu, uint8_t y)
{
    int row = (int)ppu->scanline - y;
    return row >= 0 && row < sprite_height(ppu);
}

static void advance_primary_sprite(SdnesPpu *ppu)
{
    ppu->primary_scan_wrapped |= ppu->oam_address >= 0xfcu;
    ppu->oam_address = (uint8_t)(ppu->oam_address + 4u);
}

static void advance_primary_byte(SdnesPpu *ppu)
{
    ppu->primary_scan_wrapped |= ppu->oam_address == UINT8_MAX;
    ppu->oam_address = (uint8_t)(ppu->oam_address + 1u);
}

static void search_overflow(SdnesPpu *ppu)
{
    if (ppu->overflow_copy_remaining > 0) {
        --ppu->overflow_copy_remaining;
        advance_primary_byte(ppu);
        if (ppu->overflow_copy_remaining == 0)
            ppu->oam_address &= 0xfcu;
    } else if (ppu->overflow_candidate_found) {
        advance_primary_sprite(ppu);
    } else if (sprite_in_range(ppu, ppu->oam_read_latch)) {
        ppu->sprite_overflow = true;
        ppu->overflow_candidate_found = true;
        ppu->overflow_copy_remaining = 3;
        advance_primary_byte(ppu);
    } else {
        /* The sprite and byte indices advance without carry. A later
           comparison may interpret a tile or attribute byte as Y. */
        unsigned int byte_in_sprite = (ppu->oam_address + 1u) & 3u;
        advance_primary_sprite(ppu);
        ppu->oam_address = (uint8_t)((ppu->oam_address & 0xfcu) | byte_in_sprite);
    }
}

static void clock_evaluation_write(SdnesPpu *ppu)
{
    unsigned int address = ppu->secondary_write_address;
    if (ppu->primary_scan_wrapped) {
        advance_primary_sprite(ppu);
        /* With primary OAM wrapped the even dot reads secondary OAM. */
        ppu->oam_read_latch = ppu->secondary_oam[address & 0x1fu];
        return;
    }
    if (address == sizeof ppu->secondary_oam) {
        search_overflow(ppu);
        ppu->oam_read_latch = ppu->secondary_oam[0];
        return;
    }

    ppu->secondary_oam[address] = ppu->oam_read_latch;
    if (ppu->copy_bytes_remaining > 0) {
        --ppu->copy_bytes_remaining;
        ++ppu->secondary_write_address;
        advance_primary_byte(ppu);
        /* The range comparator sees X on the final copied byte. */
        if (ppu->copy_bytes_remaining == 0 && !sprite_in_range(ppu, ppu->oam_read_latch))
            ppu->oam_address &= 0xfcu;
    } else if (sprite_in_range(ppu, ppu->oam_read_latch)) {
        ppu->secondary_sprite_zero[address / 4u] = ppu->oam_address == ppu->evaluation_start_address;
        ppu->copy_bytes_remaining = 3;
        ++ppu->secondary_write_address;
        advance_primary_byte(ppu);
    } else {
        advance_primary_sprite(ppu);
        ppu->oam_address &= 0xfcu;
    }
}

static void clock_sprite_fetch(SdnesPpu *ppu, bool rendering_was_enabled)
{
    ppu->oam_address = 0;
    unsigned int offset = ppu->dot - 257u;
    unsigned int slot = offset / 8u;
    ppu->sprite_fetch_slot = slot;
    uint8_t secondary = ppu->secondary_oam[ppu->secondary_fetch_address];
    /* After rendering resumes, the output loader still sees the previously
       latched primary byte. The Y comparator sees the selected secondary byte. */
    uint8_t load = rendering_was_enabled ? secondary : ppu->oam_read_latch;
    ppu->oam_read_latch = secondary;
    SdnesSprite *sprite = &ppu->sprites[slot];
    switch (offset & 7u) {
    case 0: {
        ppu->sprite_fetch_y = secondary;
        /* Pre-render preserves secondary OAM; its 8-bit comparator sees line 5. */
        int row = (int)(ppu->scanline & 0xffu) - secondary;
        sprite->active = slot * 4u < ppu->secondary_write_address &&
            (ppu->scanline != PPU_PRERENDER_LINE || (row >= 0 && row < sprite_height(ppu)));
        sprite->sprite_zero = sprite->active && ppu->secondary_sprite_zero[slot];
        break;
    }
    case 1: ppu->sprite_fetch_tile = load; break;
    case 2: sprite->attributes = load; break;
    case 3: sprite->x_counter = load; break;
    }
}

void sdnes_ppu_clock_sprite_evaluation(SdnesPpu *ppu, bool rendering_was_enabled)
{
    unsigned int dot = ppu->dot;
    bool visible_line = ppu->scanline < PPU_VISIBLE_LINES;
    /* The even evaluation dot may finish the preceding odd dot's read. */
    bool finish_write = rendering_was_enabled && visible_line &&
                        dot >= 66 && dot <= 256 && (dot & 1u) == 0;
    if (!sdnes_ppu_rendering_addressing(ppu) && !finish_write) {
        ppu->oam_read_latch = ppu->primary_oam[ppu->oam_address];
        return;
    }

    if (visible_line && dot >= 1 && dot <= 64) {
        ppu->oam_read_latch = UINT8_MAX;
        if ((dot & 1u) == 0)
            ppu->secondary_oam[(dot >> 1) - 1u] = UINT8_MAX;
    } else if (visible_line && dot >= 65 && dot <= 256) {
        if (dot == 65)
            begin_evaluation(ppu);
        if ((dot & 1u) != 0) {
            ppu->oam_read_latch = ppu->primary_oam[ppu->oam_address];
        } else {
            clock_evaluation_write(ppu);
            if (ppu->secondary_write_address == sizeof ppu->secondary_oam)
                ppu->secondary_increment_inhibited = true;
        }
    } else if (dot >= 257 && dot <= 320) {
        clock_sprite_fetch(ppu, rendering_was_enabled);
    } else if (dot >= 321) {
        ppu->oam_read_latch = ppu->secondary_oam[ppu->secondary_fetch_address];
    }
}

void sdnes_ppu_clock_sprite_fetch_address(SdnesPpu *ppu, bool rendering_was_enabled)
{
    /* This strobe sees the render gate from the preceding dot. */
    if (rendering_was_enabled && (ppu->scanline < PPU_VISIBLE_LINES ||
                                 ppu->scanline == PPU_PRERENDER_LINE) &&
        ppu->dot >= 258 && ppu->dot <= 321 && ((ppu->dot - 257u) & 7u) <= 3u &&
        !ppu->secondary_increment_inhibited) {
        ppu->secondary_fetch_address = (ppu->secondary_fetch_address + 1u) & 0x1fu;
        ppu->secondary_increment_inhibited = ppu->secondary_fetch_address == 0;
    }
}

void sdnes_ppu_finish_oam_dot(SdnesPpu *ppu, bool rendering_was_enabled)
{
    if (!rendering_was_enabled)
        return;
    unsigned int line = ppu->scanline;
    unsigned int dot = ppu->dot;
    /* The qualified render-disable outcome advances primary OAM by one byte. */
    if (!ppu->rendering_enabled && line < PPU_VISIBLE_LINES && dot >= 65 && dot <= 256)
        ppu->oam_address = (uint8_t)(ppu->oam_address + 1u);
    if ((line < PPU_VISIBLE_LINES || line == PPU_PRERENDER_LINE) &&
        (dot == 64 || dot == 256 || dot == 340)) {
        ppu->secondary_fetch_address = 0;
        ppu->secondary_increment_inhibited = false;
        ppu->blanked_secondary_row = 0;
    }
}

static uint16_t sprite_pattern_address(const SdnesPpu *ppu)
{
    const SdnesSprite *sprite = &ppu->sprites[ppu->sprite_fetch_slot];
    unsigned int tile = sprite->active ? ppu->sprite_fetch_tile : 0xffu;
    int line = ppu->scanline == PPU_PRERENDER_LINE && !sprite->active ?
        -1 : (int)(ppu->scanline & 0xffu);
    unsigned int last_row = (unsigned int)sprite_height(ppu) - 1u;
    unsigned int row = (unsigned int)(line - ppu->sprite_fetch_y) & last_row;
    if ((sprite->attributes & 0x80u) != 0)
        row = last_row - row;
    if (last_row == 15) {
        /* The tile's low bit selects the bank and its even/odd pair supplies both halves. */
        return (uint16_t)(((tile & 1u) << 12) | ((tile & 0xfeu) << 4) |
                          ((row & 8u) << 1) | (row & 7u));
    }
    unsigned int table = (ppu->control & 8u) != 0 ? 0x1000u : 0u;
    return (uint16_t)(table | (tile << 4) | row);
}

bool sdnes_ppu_sprite_fetch(const SdnesPpu *ppu, SdnesPpuMemoryAccess *access)
{
    uint16_t address;
    SdnesPpuReadTarget target;
    switch ((ppu->dot - 257u) & 7u) {
    case 0: case 2:
        address = sdnes_ppu_nametable_address(ppu);
        target = PPU_READ_DUMMY;
        break;
    case 4:
        address = sprite_pattern_address(ppu);
        target = PPU_READ_SPRITE_LOW;
        break;
    case 6:
        address = (uint16_t)(sprite_pattern_address(ppu) + 8u);
        target = PPU_READ_SPRITE_HIGH;
        break;
    default:
        return false;
    }
    *access = (SdnesPpuMemoryAccess){.address = address, .read = true, .target = target};
    return true;
}

uint8_t sdnes_ppu_compose_sprite(SdnesPpu *ppu, uint8_t x, uint8_t background)
{
    if (!ppu->rendering_enabled || (ppu->mask & 0x10u) == 0 ||
        (x < 8 && (ppu->mask & 4u) == 0))
        return background;

    for (unsigned int slot = 0; slot < 8; ++slot) {
        const SdnesSprite *sprite = &ppu->sprites[slot];
        if (!sprite->active || sprite->counting_x)
            continue;
        unsigned int bit = (sprite->attributes & 0x40u) != 0 ? 1u : 0x80u;
        unsigned int pattern = ((sprite->pattern_low & bit) != 0 ? 1u : 0u) |
                               ((sprite->pattern_high & bit) != 0 ? 2u : 0u);
        if (pattern == 0)
            continue;
        if (sprite->sprite_zero && background != 0 && x != 255)
            ppu->sprite_zero_hit_pending = true;
        /* The first opaque sprite hides lower-priority sprites even behind BG. */
        if (background != 0 && (sprite->attributes & 0x20u) != 0)
            return background;
        return (uint8_t)(0x10u | ((sprite->attributes & 3u) << 2) | pattern);
    }
    return background;
}

static void start_countdowns(SdnesPpu *ppu)
{
    for (unsigned int slot = 0; slot < 8; ++slot)
        ppu->sprites[slot].counting_x = ppu->sprites[slot].x_counter != 0;
    ppu->sprite_countdown_requested = false;
}

void sdnes_ppu_clock_sprite_output(SdnesPpu *ppu)
{
    if (ppu->dot == 339 && sdnes_ppu_rendering_addressing(ppu))
        ppu->sprite_countdown_requested = true;
    if (ppu->dot == 340 && ppu->sprite_countdown_requested)
        start_countdowns(ppu);
    if (!sdnes_ppu_visible_dot(ppu))
        return;

    for (unsigned int slot = 0; slot < 8; ++slot) {
        SdnesSprite *sprite = &ppu->sprites[slot];
        if (sprite->counting_x) {
            if (sprite->x_counter != 0)
                --sprite->x_counter;
            sprite->counting_x = sprite->x_counter != 0;
        } else if (ppu->rendering_enabled) {
            if ((sprite->attributes & 0x40u) != 0) {
                sprite->pattern_low >>= 1;
                sprite->pattern_high >>= 1;
            } else {
                sprite->pattern_low = (uint8_t)((unsigned int)sprite->pattern_low << 1);
                sprite->pattern_high = (uint8_t)((unsigned int)sprite->pattern_high << 1);
            }
        }
    }
    if (ppu->scanline == 0 && ppu->dot == 1 && ppu->sprite_countdown_requested)
        start_countdowns(ppu);
}

void sdnes_ppu_reset_sprites(SdnesPpu *ppu)
{
    memset(ppu->secondary_oam, UINT8_MAX, sizeof ppu->secondary_oam);
    begin_evaluation(ppu);
    for (unsigned int slot = 0; slot < 8; ++slot) {
        ppu->sprites[slot].active = false;
        ppu->sprites[slot].counting_x = false;
    }
    ppu->sprite_zero_hit_pending = false;
    ppu->sprite_countdown_requested = false;
    ppu->oam_read_latch = 0;
    ppu->blanked_secondary_row = 0;
    ppu->secondary_fetch_address = 0;
    ppu->secondary_increment_inhibited = false;
}
