#ifndef SDNES_PPU_H
#define SDNES_PPU_H

#include "bus.h"

enum {
    PPU_TRANSITIONS_PER_DOT = 8,
    PPU_LAST_DOT = 340,
    PPU_VBLANK_START_LINE = 241,
    PPU_PRERENDER_LINE = 261,
    PPU_VISIBLE_LINES = 240
};

typedef struct {
    uint8_t x;
    uint8_t y;
    uint8_t color;
    uint8_t emphasis;
} SdnesPixel;

typedef struct {
    bool latch_address;
    bool read;
    bool write;
} SdnesPpuMemoryStrobes;

typedef enum {
    PPU_MEMORY_IDLE,
    PPU_MEMORY_ADDRESS,
    PPU_MEMORY_DATA
} SdnesPpuMemoryPhase;

typedef enum {
    PPU_READ_CPU_BUFFER,
    PPU_READ_NAMETABLE,
    PPU_READ_ATTRIBUTE,
    PPU_READ_PATTERN_LOW,
    PPU_READ_PATTERN_HIGH,
    PPU_READ_SPRITE_LOW,
    PPU_READ_SPRITE_HIGH,
    PPU_READ_DUMMY
} SdnesPpuReadTarget;

typedef struct {
    uint16_t address;
    bool read;
    uint8_t data;
    SdnesPpuReadTarget target;
} SdnesPpuMemoryAccess;

typedef struct {
    bool active;
    bool sprite_zero;
    bool counting_x;
    uint8_t x_counter;
    uint8_t attributes;
    uint8_t pattern_low;
    uint8_t pattern_high;
} SdnesSprite;

typedef struct {
    uint8_t tile;
    uint8_t attribute_palette;
    unsigned int attribute_shift;
    uint8_t fetched_low;
    uint8_t fetched_high;
    uint16_t pattern_low;
    uint16_t pattern_high;
    uint16_t attribute_low;
    uint16_t attribute_high;
    bool ran_on_previous_dot;
} SdnesBackground;

typedef struct {
    /* Raster and output */
    unsigned int startup_offset;
    unsigned int initial_dot_delay;
    unsigned int dot_phase;
    unsigned int scanline;
    unsigned int dot;
    bool first_dot_boundary;
    bool dot_boundary;
    bool dot_advance_pending;
    bool odd_frame;
    bool register_warmup;
    bool vblank;
    bool suppress_vblank;
    bool sprite_zero_hit;
    bool sprite_overflow;
    bool cpu_visible_sprite_overflow;
    bool rendering_enabled;
    bool pixel_valid;
    SdnesPixel pixel;

    /* CPU port and scroll registers */
    uint8_t control;
    uint8_t mask;
    uint8_t palette[32];
    uint64_t io_bit_refresh[8];
    uint64_t master_transition;
    uint8_t cpu_io_latch;
    uint8_t cpu_read_data;
    bool cpu_access_selected;
    bool cpu_access_read;
    bool control_write_latched;
    uint8_t selected_register;
    uint8_t vram_read_buffer;
    uint16_t v;
    uint16_t t;
    uint8_t fine_x;
    bool second_scroll_write;
    unsigned int address_copy_delay;
    uint16_t address_copy_value;
    bool increment_vram_pending;
    unsigned int vram_read_holdoff;
    bool start_rendering_read_on_close;
    int horizontal_copy_cpu_d0;

    /* PPU memory port */
    SdnesPpuMemoryPhase memory_phase;
    unsigned int rendering_read_strobe_dots;
    SdnesPpuMemoryAccess current_access;
    SdnesPpuMemoryAccess pending_access;
    bool memory_access_pending;
    uint16_t upper_memory_address;
    SdnesPpuMemoryStrobes memory_strobes;

    SdnesBackground background;

    /* Sprite evaluation and rendering */
    uint8_t primary_oam[256];
    uint8_t secondary_oam[32];
    bool secondary_sprite_zero[8];
    SdnesSprite sprites[8];
    uint8_t oam_address;
    uint8_t oam_read_latch;
    unsigned int blanked_secondary_row;
    unsigned int secondary_fetch_address;
    bool secondary_increment_inhibited;
    uint8_t evaluation_start_address;
    unsigned int secondary_write_address;
    unsigned int copy_bytes_remaining;
    bool primary_scan_wrapped;
    unsigned int overflow_copy_remaining;
    bool overflow_candidate_found;
    unsigned int sprite_fetch_slot;
    uint8_t sprite_fetch_y;
    uint8_t sprite_fetch_tile;
    bool sprite_zero_hit_pending;
    bool sprite_countdown_requested;
} SdnesPpu;

typedef struct {
    int data_drive;
    bool restarted_rendering_read;
    bool undefined_write;
} SdnesPpuCpuPort;

typedef enum {
    PPU_SAMPLE_OK,
    PPU_SAMPLE_UNDEFINED_REFILL,
    PPU_SAMPLE_UNDEFINED_MEMORY_READ
} SdnesPpuSample;

bool sdnes_ppu_power(SdnesPpu *ppu, unsigned int startup_offset);
void sdnes_ppu_apply_reset(SdnesPpu *ppu, bool released);
unsigned int sdnes_ppu_next_dot(const SdnesPpu *ppu, bool reset_released);
bool sdnes_ppu_nmi_n(const SdnesPpu *ppu, bool reset_released);
SdnesPpuSample sdnes_ppu_clock(SdnesPpu *ppu, unsigned int transitions, bool reset_released,
                              SdnesBusSample previous_cpu_data, SdnesBusSample previous_memory_data);
/* Returns a replacement drive byte when a held $2002 read changes. */
int sdnes_ppu_advance_dot(SdnesPpu *ppu);
SdnesPpuCpuPort sdnes_ppu_settle_cpu_port(SdnesPpu *ppu, bool selected, uint16_t address,
                                       bool read, bool reset_released, SdnesBusSample previous_data);
void sdnes_ppu_latch_control_write(SdnesPpu *ppu, bool reset_released, SdnesBusSample data);
int sdnes_ppu_publish_memory(SdnesPpu *ppu);
uint8_t sdnes_ppu_read_io_latch(const SdnesPpu *ppu);

#endif
