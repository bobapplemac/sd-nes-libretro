#ifndef SDNES_PPU_PIPELINE_H
#define SDNES_PPU_PIPELINE_H

#include "ppu.h"

enum { PPU_ADDRESS_MASK = 0x3fff, PPU_HORIZONTAL_SCROLL_MASK = 0x041f };

bool sdnes_ppu_rendering_addressing(const SdnesPpu *ppu);
bool sdnes_ppu_visible_dot(const SdnesPpu *ppu);
bool sdnes_ppu_coarse_x_dot(const SdnesPpu *ppu);
uint16_t sdnes_ppu_nametable_address(const SdnesPpu *ppu);
uint8_t sdnes_ppu_read_palette(const SdnesPpu *ppu, uint16_t address);

SdnesPpuSample sdnes_ppu_sample_memory(SdnesPpu *ppu, SdnesBusSample data);
void sdnes_ppu_advance_memory(SdnesPpu *ppu, uint16_t nametable_before_scroll);
void sdnes_ppu_clock_scroll(SdnesPpu *ppu, bool rendering_was_enabled);
int sdnes_ppu_refresh_sprite_status(SdnesPpu *ppu);
void sdnes_ppu_reset_ports(SdnesPpu *ppu);

void sdnes_ppu_clock_background(SdnesPpu *ppu, bool rendering_was_enabled);
uint16_t sdnes_ppu_background_pattern_address(const SdnesPpu *ppu);
void sdnes_ppu_select_pixel(SdnesPpu *ppu);
bool sdnes_ppu_rendering_fetch(SdnesPpu *ppu, uint16_t nametable_before_scroll,
                               SdnesPpuMemoryAccess *access);
void sdnes_ppu_latch_memory_read(SdnesPpu *ppu, SdnesPpuReadTarget target, uint8_t data);

void sdnes_ppu_clock_oam_handoff(SdnesPpu *ppu, bool rendering_was_enabled);
void sdnes_ppu_clock_sprite_fetch_address(SdnesPpu *ppu, bool rendering_was_enabled);
void sdnes_ppu_clock_sprite_evaluation(SdnesPpu *ppu, bool rendering_was_enabled);
void sdnes_ppu_finish_oam_dot(SdnesPpu *ppu, bool rendering_was_enabled);
void sdnes_ppu_clock_sprite_output(SdnesPpu *ppu);
void sdnes_ppu_reset_sprites(SdnesPpu *ppu);
bool sdnes_ppu_sprite_fetch(const SdnesPpu *ppu, SdnesPpuMemoryAccess *access);
uint8_t sdnes_ppu_compose_sprite(SdnesPpu *ppu, uint8_t x, uint8_t background);

#endif
