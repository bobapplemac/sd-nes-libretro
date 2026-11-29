#include "board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(bool condition, const char *description)
{
    if (!condition) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static SdnesBusSample driven(uint8_t value)
{
    return (SdnesBusSample){.value = value, .known = UINT8_MAX, .driven = UINT8_MAX};
}

static void clock_ppu(SdnesPpu *ppu, unsigned int transitions, uint8_t memory_data)
{
    ppu->master_transition += transitions;
    check(sdnes_ppu_clock(ppu, transitions, true, driven(0), driven(memory_data)) == PPU_SAMPLE_OK,
          "The PPU sampled a fully driven test bus");
}

static int advance_dot(SdnesPpu *ppu, uint8_t memory_data)
{
    clock_ppu(ppu, sdnes_ppu_next_dot(ppu, true), memory_data);
    int drive = sdnes_ppu_advance_dot(ppu);
    sdnes_ppu_publish_memory(ppu);
    return drive;
}

static void advance_dots(SdnesPpu *ppu, unsigned int count, uint8_t memory_data)
{
    for (unsigned int i = 0; i < count; ++i)
        advance_dot(ppu, memory_data);
}

static void start(SdnesPpu *ppu, unsigned int offset)
{
    check(sdnes_ppu_power(ppu, offset), "Admit the PPU startup alignment");
    sdnes_ppu_apply_reset(ppu, true);
    if (offset != 0)
        advance_dots(ppu, 1, 0);
}

static SdnesPpuCpuPort select_register(SdnesPpu *ppu, uint8_t reg, bool read)
{
    return sdnes_ppu_settle_cpu_port(ppu, true, (uint16_t)(0x2000u | reg), read, true, (SdnesBusSample){0});
}

static void close_register(SdnesPpu *ppu, bool read, SdnesBusSample data)
{
    SdnesPpuCpuPort result = sdnes_ppu_settle_cpu_port(ppu, false, 0, read, true, data);
    check(!result.undefined_write, "A selected write closes on its driven byte");
}

static void write_register(SdnesPpu *ppu, uint8_t reg, uint8_t value)
{
    select_register(ppu, reg, false);
    SdnesBusSample data = driven(value);
    sdnes_ppu_latch_control_write(ppu, true, data);
    close_register(ppu, false, data);
}

static int read_register(SdnesPpu *ppu, uint8_t reg)
{
    SdnesPpuCpuPort port = select_register(ppu, reg, true);
    close_register(ppu, true, (SdnesBusSample){0});
    return port.data_drive;
}

static void check_vblank(unsigned int offset)
{
    SdnesPpu ppu;
    start(&ppu, offset);
    clock_ppu(&ppu, 7, 0);
    check(!ppu.dot_boundary && ppu.dot == 0, "First raster dot waits through offset plus seven transitions");
    advance_dots(&ppu, 1, 0);
    check(ppu.dot == 1 && ppu.master_transition == offset + 8u, "First regular dot uses the selected alignment");
    advance_dots(&ppu, 241u * 341u - 1u, 0);
    check(ppu.scanline == 241 && ppu.dot == 0 && !ppu.vblank, "VBL starts at dot 1");

    SdnesPpu after = ppu;
    advance_dots(&after, 1, 0);
    check((read_register(&after, 2) & 0x80) != 0 && !after.vblank,
          "Reading status after the set samples and clears VBL");

    SdnesPpu coincident = ppu;
    clock_ppu(&coincident, 8, 0);
    check((read_register(&coincident, 2) & 0x80) == 0, "CPU status samples before the coincident raster update");
    sdnes_ppu_advance_dot(&coincident);
    check(!coincident.vblank && sdnes_ppu_nmi_n(&coincident, true), "Same-edge status read suppresses VBL");

    check((read_register(&ppu, 2) & 0x80) == 0, "Reading at dot 0 samples the old VBL level");
    advance_dots(&ppu, 1, 0);
    check(!ppu.vblank && sdnes_ppu_nmi_n(&ppu, true), "Reading at dot 0 suppresses the next VBL and NMI");
}

static void address(SdnesPpu *ppu, uint16_t value)
{
    write_register(ppu, 6, (uint8_t)(value >> 8));
    write_register(ppu, 6, (uint8_t)value);
    advance_dots(ppu, 3, 0);
}

static void check_port_memory(void)
{
    SdnesPpu ppu;
    start(&ppu, 0);
    advance_dots(&ppu, 261u * 341u, 0);
    write_register(&ppu, 0, 0x81);
    write_register(&ppu, 1, 0x18);
    write_register(&ppu, 5, 0x97);
    write_register(&ppu, 6, 0x20);
    write_register(&ppu, 3, 0x11);
    write_register(&ppu, 4, 0xa5);
    check(!ppu.register_warmup && ppu.control == 0 && ppu.mask == 0 &&
          ppu.t == 0 && !ppu.second_scroll_write && ppu.primary_oam[0x11] == 0xa5,
          "Warmup blocks $2000/$2001/$2005/$2006 while OAM is accessible");
    advance_dots(&ppu, 1, 0);
    write_register(&ppu, 0, 0x81);
    write_register(&ppu, 5, 0x97);
    check(ppu.register_warmup && ppu.control == 0x81 && ppu.t == 0x0412 &&
          ppu.fine_x == 7 && ppu.second_scroll_write, "Ports respond after the pre-render warmup dot");
    read_register(&ppu, 2); /* Clear the first/second write latch. */

    write_register(&ppu, 6, 0x20);
    write_register(&ppu, 6, 0);
    advance_dots(&ppu, 2, 0);
    check(ppu.v == 0, "The VRAM address remains unchanged for two dots");
    advance_dots(&ppu, 1, 0);
    check(ppu.v == 0x2000, "The VRAM address copies on the third dot");
    check(read_register(&ppu, 7) == 0, "External $2007 reads first return the old buffer");
    advance_dots(&ppu, 1, 0xa5);
    check(ppu.memory_strobes.latch_address && ppu.upper_memory_address == 0x2000,
          "The PPU publishes the CPU-selected address before reading data");
    advance_dots(&ppu, 1, 0xa5);
    check(ppu.memory_strobes.read, "The PPU asserts the external read strobe on the next dot");
    advance_dots(&ppu, 1, 0xa5);
    check(ppu.vram_read_buffer == 0xa5 && ppu.v == 0x2001, "The external byte refills the buffer and $2007 increments v");

    address(&ppu, 0x3f10);
    write_register(&ppu, 7, 0x7f);
    advance_dots(&ppu, 1, 0);
    address(&ppu, 0x3f00);
    write_register(&ppu, 3, 0x80);
    check(ppu.palette[0] == 0x3f && read_register(&ppu, 7) == 0xbf,
          "Palette read uses the mirror and preserves the retained upper bits");
    advance_dots(&ppu, 1, 0x96);
    check(ppu.memory_strobes.latch_address && ppu.upper_memory_address == 0x2f00,
          "Palette reads refill from the shadow nametable");
    advance_dots(&ppu, 2, 0x96);
    address(&ppu, 0x2123);
    sdnes_ppu_apply_reset(&ppu, false);
    check(ppu.v == 0x2123 && ppu.palette[0] == 0x3f && ppu.primary_oam[0x11] == 0xa5 &&
          !ppu.register_warmup && ppu.control == 0, "Warm reset preserves v, OAM and palette and resets the CPU port");
}

static void check_control_latch(void)
{
    SdnesPpu ppu;
    start(&ppu, 0);
    write_register(&ppu, 3, 0xa5);
    ppu.master_transition = 2858943;
    check(read_register(&ppu, 0) == 0xa5, "Write-only port returns retained bits before decay");
    ++ppu.master_transition;
    check(read_register(&ppu, 0) == 0, "Write-only port bits decay at the digital boundary");

    ppu.register_warmup = true;
    ppu.vblank = true;
    select_register(&ppu, 0, false);
    sdnes_ppu_latch_control_write(&ppu, true, (SdnesBusSample){.value = 0x81, .known = UINT8_MAX});
    check(sdnes_ppu_nmi_n(&ppu, true), "Undriven retained data cannot update PPUCTRL");
    sdnes_ppu_latch_control_write(&ppu, true, driven(0x81));
    check(!sdnes_ppu_nmi_n(&ppu, true) && ppu.t == 0x0400,
          "The first driven PPUCTRL byte updates NMI between dots");
    sdnes_ppu_latch_control_write(&ppu, true, driven(0));
    close_register(&ppu, false, driven(0));
    check(ppu.control == 0x81, "Later values during the same select cannot replace the latched byte");
    select_register(&ppu, 0, false);
    sdnes_ppu_apply_reset(&ppu, false);
    sdnes_ppu_latch_control_write(&ppu, false, driven(0x81));
    check(ppu.control == 0 && !ppu.cpu_access_selected, "Reset cancels an unfinished PPUCTRL write");
}

static void check_idle_address(void)
{
    SdnesPpu ppu;
    start(&ppu, 0);
    ppu.v = 0x1234;
    sdnes_ppu_publish_memory(&ppu);
    check(ppu.upper_memory_address == 0x1200 && !ppu.memory_strobes.read,
          "During blanking the PPU exposes its VRAM address without reading");
    ppu.v = 0x2345;
    ppu.control = 0x10;
    ppu.rendering_enabled = true;
    ppu.scanline = 261;
    ppu.upper_memory_address = 0x2300;
    sdnes_ppu_publish_memory(&ppu);
    check(ppu.upper_memory_address == 0x2300, "The pre-render idle dot retains the address");
    ppu.scanline = 0;
    sdnes_ppu_publish_memory(&ppu);
    check((ppu.upper_memory_address & 0x1000u) != 0 && !ppu.memory_strobes.read,
          "The visible idle dot presents the background pattern address");
}

static void check_terminal_scroll(bool was_rendering)
{
    SdnesPpu ppu;
    start(&ppu, 0);
    advance_dots(&ppu, 261u * 341u + 1u, 0);
    address(&ppu, 0x2000);
    write_register(&ppu, 1, was_rendering ? 0x08 : 0);
    advance_dots(&ppu, 341u - ppu.dot + 255u, 0);
    unsigned int old_fine_y = ppu.v & 0x7000u;
    write_register(&ppu, 1, was_rendering ? 0 : 0x08);
    advance_dots(&ppu, 1, 0);
    unsigned int fine_y = old_fine_y + (was_rendering ? 0x1000u : 0);
    check(ppu.scanline == 0 && ppu.dot == 256 && (ppu.v & 0x7000u) == (fine_y & 0x7000u),
          "The terminal Y clock samples rendering before the mask transition");
}

static void check_final_dummy_fetch(bool odd_frame)
{
    SdnesPpu ppu;
    start(&ppu, 0);
    advance_dots(&ppu, 261u * 341u + 1u, 0);
    address(&ppu, 0x2000);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 339u - ppu.dot, 0);
    if (odd_frame)
        advance_dots(&ppu, 262u * 341u, 0);
    check(ppu.odd_frame == odd_frame && ppu.scanline == 261 && ppu.dot == 339 &&
          ppu.memory_strobes.latch_address && !ppu.memory_strobes.read &&
          ppu.current_access.address == 0x2002, "The last dummy fetch latches the third nametable entry");
    uint64_t address_edge = ppu.master_transition;
    advance_dots(&ppu, 1, 0xa5);
    check(ppu.scanline == (odd_frame ? 0u : 261u) && ppu.dot == (odd_frame ? 0u : 340u) &&
          ppu.master_transition == address_edge + 8u && ppu.memory_strobes.read &&
          !ppu.memory_strobes.latch_address && ppu.current_access.address == 0x2002,
          "The final dummy read completes even when the odd frame skips a dot");
    if (!odd_frame) {
        advance_dots(&ppu, 1, 0xa5);
        check(ppu.scanline == 0 && ppu.dot == 0 && !ppu.memory_strobes.latch_address &&
              !ppu.memory_strobes.read, "The even frame has an idle dot after the dummy read");
    }
    check(!ppu.pixel_valid, "The dummy read and the idle dot produce no pixel");
    advance_dots(&ppu, 1, 0xa5);
    check(ppu.scanline == 0 && ppu.dot == 1 && ppu.pixel_valid && ppu.pixel.x == 0 &&
          ppu.master_transition == address_edge + (odd_frame ? 16u : 24u),
          "The first pixel follows the exact odd or even frame boundary");
}

static void start_warm(SdnesPpu *ppu)
{
    start(ppu, 0);
    advance_dots(ppu, 261u * 341u + 1u, 0);
}

static void check_background_reload(unsigned int disable_after_dot, uint16_t expected_high)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    advance_dots(&ppu, 341u - ppu.dot, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, disable_after_dot - 1u, 0);
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 1, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 9u - ppu.dot, 0);
    check(ppu.dot == 9 && ppu.background.pattern_low == 0 &&
          ppu.background.pattern_high == expected_high,
          "The tile reload depends on the rendering state of the preceding dot");
    advance_dots(&ppu, 1, 0);
    check(ppu.background.pattern_high == (((unsigned int)expected_high << 1) | 1u),
          "Between reloads the high plane shifts in a one");
}

static void check_rendering_write(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    address(&ppu, 0x21a5);
    advance_dots(&ppu, 8u - ppu.dot, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 1, 0);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x21a5,
          "The renderer latches the address before the CPU $2007 write");

    write_register(&ppu, 7, 0xc7);
    advance_dots(&ppu, 1, 0);
    check(ppu.memory_strobes.write && ppu.current_access.address == 0x21a5 &&
          sdnes_ppu_publish_memory(&ppu) == 0xa5,
          "The rendering-time $2007 write drives the low address byte on AD");
}

static void check_scroll_copy(unsigned int write_dot, uint16_t expected)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    address(&ppu, 0x21a5);
    advance_dots(&ppu, 252u - ppu.dot, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, write_dot - 252u, 0);
    address(&ppu, 0x260f);
    check(ppu.v == expected && ppu.t == expected,
          "The delayed $2006 copy merges with the coincident rendering scroll clock");
}

static void check_blanked_color(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    address(&ppu, 0x3f05);
    write_register(&ppu, 7, 0x2d);
    advance_dots(&ppu, 1, 0);
    address(&ppu, 0x3f05);
    write_register(&ppu, 1, 0xa1);
    advance_dots(&ppu, 342u - ppu.dot, 0);
    check(ppu.pixel_valid && ppu.pixel.x == 0 && ppu.pixel.y == 0 &&
          ppu.pixel.color == 0x20 && ppu.pixel.emphasis == 5,
          "Forced blanking selects the palette address with grayscale and emphasis");
}

static void rendering_oam_write(SdnesPpu *ppu, uint8_t address_value, uint8_t next_address)
{
    write_register(ppu, 3, address_value);
    uint8_t preceding_oam[256];
    memcpy(preceding_oam, ppu->primary_oam, sizeof preceding_oam);
    write_register(ppu, 4, 0xff);
    check(ppu->oam_address == next_address && memcmp(preceding_oam, ppu->primary_oam, sizeof preceding_oam) == 0,
          "Rendering $2004 writes increment the sprite index and leave OAM unchanged");
}

static void check_oam_writes(unsigned int offset)
{
    SdnesPpu ppu;
    start(&ppu, offset);
    advance_dots(&ppu, 261u * 341u + 320u, 0);
    write_register(&ppu, 3, 0x25);
    write_register(&ppu, 4, 0xa5);
    check(ppu.oam_address == 0x26 && ppu.primary_oam[0x25] == 0xa5,
          "A forced-blank OAM write stores the unaligned byte and increments by one");
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 1, 0);
    for (unsigned int i = 0x24; i <= 0x27; ++i)
        rendering_oam_write(&ppu, (uint8_t)i, 0x28);
    write_register(&ppu, 1, 0x10);
    advance_dots(&ppu, 22, 0);
    check(ppu.scanline == 0 && ppu.dot == 2, "The next scanline is visible");
    rendering_oam_write(&ppu, 0xff, 0);
    advance_dots(&ppu, 240u * 341u - 3u, 0);
    check(ppu.scanline == 239 && ppu.dot == 340, "The last visible scanline still gates OAM writes");
    rendering_oam_write(&ppu, 0xfd, 0);
    advance_dots(&ppu, 1, 0);
    write_register(&ppu, 3, 0xff);
    write_register(&ppu, 4, 0x5a);
    check(ppu.scanline == 240 && ppu.dot == 0 && ppu.oam_address == 0,
          "Post-render $2004 writes store bytes even with rendering enabled");
    write_register(&ppu, 3, 0xff);
    check(read_register(&ppu, 4) == 0x5a, "Post-render $2004 reads back primary OAM");
}

static int advance_sprite_dots(SdnesPpu *ppu, unsigned int count, const uint8_t chr[8192])
{
    int drive = SDNES_BUS_RELEASED;
    for (unsigned int i = 0; i < count; ++i) {
        uint16_t current = ppu->current_access.address;
        uint8_t data = chr != NULL && current < 8192 ? chr[current] : 0;
        drive = advance_dot(ppu, data);
    }
    return drive;
}

static void load_primary_oam(SdnesPpu *ppu, const uint8_t oam[256])
{
    write_register(ppu, 3, 0);
    for (unsigned int i = 0; i < 256; ++i)
        write_register(ppu, 4, oam[i]);
}

static void write_palette(SdnesPpu *ppu, uint16_t location, uint8_t data)
{
    address(ppu, location);
    write_register(ppu, 7, data);
    advance_dots(ppu, 1, 0);
}

static void start_sprite_fixture(SdnesPpu *ppu, uint8_t x, uint8_t attributes, uint8_t mask, bool overlap)
{
    start_warm(ppu);
    uint8_t oam[256];
    memset(oam, 0xff, sizeof oam);
    oam[0] = 0;
    oam[1] = 1;
    oam[2] = attributes;
    oam[3] = x;
    if (overlap) {
        oam[4] = 0;
        oam[5] = 1;
        oam[6] = 1;
        oam[7] = x;
    }
    load_primary_oam(ppu, oam);
    write_palette(ppu, 0x3f00, 0x0f);
    write_palette(ppu, 0x3f01, 0x11);
    write_palette(ppu, 0x3f11, 0x25);
    write_palette(ppu, 0x3f15, 0x35);
    write_register(ppu, 5, 0);
    write_register(ppu, 5, 0);
    write_register(ppu, 1, mask);
}

static void check_sprite_pixel(uint8_t x, uint8_t attributes, uint8_t mask,
                               uint8_t color, bool hit, bool overlap)
{
    SdnesPpu ppu;
    uint8_t chr[8192] = {0};
    memset(chr, 0xff, 8); /* Opaque background tile zero. */
    chr[0x10] = 0x80;
    start_sprite_fixture(&ppu, x, attributes, mask, overlap);
    advance_sprite_dots(&ppu, 683u - ppu.dot + x, chr);
    check(ppu.pixel_valid && ppu.pixel.x == x && ppu.pixel.y == 1 &&
          ppu.pixel.color == color && ppu.pixel.emphasis == 0,
          "The visible pixel reflects sprite priority and left-edge clipping");
    check(!ppu.sprite_zero_hit, "Sprite zero is clear on the pixel's comparison dot");

    SdnesPpuCpuPort port = select_register(&ppu, 2, true);
    check((port.data_drive & 0x40) == 0, "A held $2002 read initially samples sprite zero clear");
    clock_ppu(&ppu, 1, 0);
    check(!ppu.pixel_valid && !ppu.sprite_zero_hit, "Sprite zero does not latch between raster dots");
    int next_drive = advance_sprite_dots(&ppu, 1, chr);
    check(ppu.sprite_zero_hit == hit, "The hit latches on the following dot unless clipped or at X=255");
    if (hit)
        check(next_drive >= 0 && (next_drive & 0x40) != 0, "The hit updates the held status byte");
    else
        check(next_drive == SDNES_BUS_RELEASED, "Without a hit the held status byte needs no new drive");
    close_register(&ppu, true, (SdnesBusSample){0});
}

static void check_flipped_tall_sprite(void)
{
    SdnesPpu ppu;
    uint8_t chr[8192] = {[0x1037] = 1};
    uint8_t oam[256];
    memset(oam, 0xff, sizeof oam);
    oam[0] = 0;
    oam[1] = 3;
    oam[2] = 0xc0;
    oam[3] = 0;

    start_warm(&ppu);
    load_primary_oam(&ppu, oam);
    write_palette(&ppu, 0x3f11, 0x27);
    write_register(&ppu, 0, 0x20);
    write_register(&ppu, 1, 0x14);
    advance_sprite_dots(&ppu, 341u - ppu.dot + 261u, chr);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x1037,
          "The vertically flipped tall sprite fetches the selected bank and bottom row");
    advance_sprite_dots(&ppu, 2, chr);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x103f,
          "The high pattern plane is eight bytes after the low plane");
    advance_sprite_dots(&ppu, 342u - ppu.dot, chr);
    check(ppu.pixel_valid && ppu.pixel.x == 0 && ppu.pixel.y == 1 &&
          ppu.pixel.color == 0x27 && ppu.pixel.emphasis == 0,
          "The horizontally flipped sprite displays the low bit first");
}

static void check_oam_evaluation(void)
{
    SdnesPpu ppu;
    uint8_t oam[256];
    memset(oam, 0xff, sizeof oam);
    for (unsigned int sprite = 0; sprite < 8; ++sprite) {
        oam[sprite * 4u] = 0;
        oam[sprite * 4u + 1u] = (uint8_t)(sprite + 0x10u);
    }
    oam[9 * 4 + 1] = 0;
    start_warm(&ppu);
    load_primary_oam(&ppu, oam);
    write_register(&ppu, 1, 0x18);
    advance_sprite_dots(&ppu, 341u - ppu.dot + 64u, NULL);
    check(read_register(&ppu, 4) == 0xff && ppu.secondary_oam[0] == 0xff,
          "Secondary OAM is cleared before evaluation starts");
    advance_sprite_dots(&ppu, 1, NULL);
    check(read_register(&ppu, 4) == 0 && ppu.secondary_oam[0] == 0xff,
          "The odd dot reads primary OAM before the even write");
    advance_sprite_dots(&ppu, 1, NULL);
    check(ppu.secondary_oam[0] == 0, "The even dot copies the latched primary byte");
    advance_sprite_dots(&ppu, 130u - ppu.dot, NULL);
    check(!ppu.sprite_overflow && ppu.secondary_oam[29] == 0x17, "The eighth sprite is present before overflow");
    advance_sprite_dots(&ppu, 2, NULL);
    check(ppu.sprite_overflow && (read_register(&ppu, 2) & 0x20) == 0,
          "The diagonal comparison sets overflow before the CPU status latch is updated");
    advance_sprite_dots(&ppu, 1, NULL);
    check((read_register(&ppu, 2) & 0x20) != 0, "The status bit becomes visible on the following dot");
    sdnes_ppu_apply_reset(&ppu, false);
    sdnes_ppu_apply_reset(&ppu, true);
    check((read_register(&ppu, 2) & 0x20) == 0, "Warm reset clears sprite overflow");
}

static void start_eight_sprites(SdnesPpu *ppu)
{
    uint8_t oam[256] = {0};
    for (unsigned int sprite = 0; sprite < 64; ++sprite) {
        oam[sprite * 4u] = sprite < 8 ? (uint8_t)(sprite + 1u) : UINT8_MAX;
        oam[sprite * 4u + 3u] = (uint8_t)(0x80u + sprite);
    }
    start_warm(ppu);
    load_primary_oam(ppu, oam);
    write_register(ppu, 1, 0x18);
}

static void check_secondary_address_retention(unsigned int blank_after_dot, uint8_t initial_oam_read)
{
    SdnesPpu ppu;
    start_eight_sprites(&ppu);
    advance_dots(&ppu, 9u * 341u - ppu.dot + blank_after_dot, 0);
    check(ppu.scanline == 8 && ppu.dot == blank_after_dot && read_register(&ppu, 4) == initial_oam_read,
          "The OAM read before blanking reflects the selected secondary address");
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 18, 0);
    write_register(&ppu, 1, 0x18);
    advance_dots(&ppu, 324u - ppu.dot, 0);
    check(ppu.secondary_oam[24] == 7 && read_register(&ppu, 4) == 7,
          "Forced blanking preserves the secondary address for resumed fetches");
}

static void check_secondary_full(bool blank_reset)
{
    SdnesPpu ppu;
    start_eight_sprites(&ppu);
    advance_dots(&ppu, 9u * 341u - ppu.dot + 254u, 0);
    if (blank_reset) {
        write_register(&ppu, 1, 0);
        advance_dots(&ppu, 2, 0);
        write_register(&ppu, 1, 0x18);
    }
    advance_dots(&ppu, 260u - ppu.dot, 0);
    check(ppu.scanline == 8 && ppu.dot == 260 && read_register(&ppu, 4) == (blank_reset ? 1 : 0x80),
          "A full secondary buffer blocks fetch increments until the evaluation reset");
}

static void check_frozen_sprite_y(void)
{
    SdnesPpu ppu;
    start_eight_sprites(&ppu);
    advance_dots(&ppu, 9u * 341u - ppu.dot + 254u, 0);
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 1, 0);
    write_register(&ppu, 3, 3);
    advance_dots(&ppu, 1, 0);
    check(ppu.oam_read_latch == 0x80 && ppu.secondary_oam[0] == 1,
          "The retained secondary byte differs from the primary latch");
    write_register(&ppu, 1, 0x18);
    advance_dots(&ppu, 5, 0);
    check(ppu.scanline == 8 && ppu.dot == 261 && ppu.memory_strobes.latch_address &&
          ppu.current_access.address == 0x0017, "The frozen secondary Y determines the fetch row after blanking");
}

static void check_sprite_countdown(unsigned int disable_dot, int expected_pixel)
{
    SdnesPpu ppu;
    uint8_t chr[8192] = {[0x10] = 0x80};
    start_sprite_fixture(&ppu, 128, 0, 0x1e, false);
    advance_sprite_dots(&ppu, 341u - ppu.dot + disable_dot, chr);
    write_register(&ppu, 1, 0);
    advance_sprite_dots(&ppu, 341u - disable_dot + 16u, chr);
    check(ppu.scanline == 1 && ppu.dot == 16 && !ppu.rendering_enabled,
          "Forced blanking reaches the early visible dots on the next line");
    write_register(&ppu, 1, 0x1e);
    int first_pixel = -1;
    for (unsigned int i = 16; i < 255; ++i) {
        advance_sprite_dots(&ppu, 1, chr);
        if (ppu.pixel_valid && ppu.pixel.color == 0x25) {
            first_pixel = ppu.pixel.x;
            break;
        }
    }
    check(first_pixel == expected_pixel, "The dot 339 sprite countdown request survives forced blanking");
}

static void check_sprite_fetch_abort(bool abort_fetch)
{
    SdnesPpu ppu;
    uint8_t chr[8192] = {[0x10] = 0xc0};
    start_sprite_fixture(&ppu, 255, 0, 0x14, false);
    advance_sprite_dots(&ppu, 341u - ppu.dot + 341u + 256u, chr);
    check(ppu.scanline == 1 && ppu.dot == 256 && ppu.pixel_valid && ppu.pixel.color == 0x25,
          "The sprite is visible at the last dot of its first line");
    advance_sprite_dots(&ppu, 1, chr);
    check(ppu.dot == 257 && ppu.memory_strobes.latch_address, "The next sprite fetch has started");
    if (abort_fetch)
        write_register(&ppu, 1, 0);
    advance_sprite_dots(&ppu, 338u - 257u, chr);
    if (abort_fetch)
        write_register(&ppu, 1, 0x14);
    advance_sprite_dots(&ppu, 4, chr);
    check(ppu.scanline == 2 && ppu.dot == 1 && ppu.pixel_valid && ppu.pixel.x == 0 &&
          ppu.pixel.color == (abort_fetch ? 0x25 : 0x0f),
          "Aborting the sprite fetch preserves the unshifted pixel for the next line");
}

static void check_pre_render_oam_handoff(unsigned int blank_after_dot, unsigned int destination_row)
{
    static const uint8_t primary_row[] = {0xa5, 0xb1, 0xe3, 0x55, 0xd7, 0xc2, 0x60, 0x64};
    SdnesPpu ppu;
    start_warm(&ppu);
    for (unsigned int sprite = 0; sprite < 64; ++sprite) {
        write_register(&ppu, 3, (uint8_t)(sprite * 4u));
        write_register(&ppu, 4, sprite == 1 ? 0 : UINT8_MAX);
    }
    write_register(&ppu, 3, 0x10);
    for (unsigned int i = 0; i < sizeof primary_row; ++i)
        write_register(&ppu, 4, primary_row[i]);
    write_register(&ppu, 3, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + blank_after_dot, 0);
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 241u * 341u + 2u - blank_after_dot, 0);
    check(ppu.scanline == 241 && ppu.dot == 2, "Select the source OAM row in vertical blank");
    write_register(&ppu, 3, 0x13);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, (261u - 241u) * 341u - 3u, 0);
    unsigned int destination = destination_row * 8u;
    check(ppu.scanline == 260 && ppu.dot == 340 && ppu.primary_oam[destination] == 0xff,
          "The destination row remains intact through the last blanking dot");
    uint8_t secondary_byte = ppu.secondary_oam[2];
    advance_dots(&ppu, 1, 0);
    check(ppu.scanline == 261 && ppu.dot == 0 &&
          memcmp(ppu.primary_oam + destination, primary_row, sizeof primary_row) == 0 &&
          memcmp(ppu.primary_oam + 0x10, primary_row, sizeof primary_row) == 0,
          "The pre-render handoff copies an intact primary row to the retained destination");
    check(ppu.secondary_oam[destination_row] == secondary_byte,
          "The secondary write at the handoff uses the retained byte");
}

static void check_stale_pre_render_sprite(void)
{
    SdnesPpu ppu;
    uint8_t oam[256];
    memset(oam, 0xff, sizeof oam);
    oam[0] = 239;
    oam[1] = 1;
    oam[2] = 0;
    oam[3] = 8;
    start_warm(&ppu);
    load_primary_oam(&ppu, oam);
    write_register(&ppu, 1, 0x14);
    advance_dots(&ppu, 341u - ppu.dot + 261u * 341u + 261u, 0);
    check(ppu.scanline == 261 && ppu.dot == 261 && ppu.secondary_oam[0] == 239 &&
          ppu.secondary_oam[1] == 1 && ppu.secondary_oam[3] == 8,
          "The last visible scanline leaves its sprite in secondary OAM");
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x0ff0,
          "The modeled pre-render slot suppresses the stale tile and selects the dummy pattern");
    advance_dots(&ppu, 2, 0);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x0ff8,
          "The dummy pattern retains its high-plane fetch");
}

static void check_partial_sprite_copy(unsigned int blank_dot, uint8_t blank_address,
                                      uint8_t blank_tile, uint8_t resumed_tile)
{
    static const uint8_t sprite_bytes[] = {0, 0x35, 0xe3, 0x7a, 0xff};
    SdnesPpu ppu;
    start_warm(&ppu);
    write_register(&ppu, 3, 0);
    for (unsigned int i = 0; i < sizeof sprite_bytes; ++i)
        write_register(&ppu, 4, sprite_bytes[i]);
    write_register(&ppu, 3, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + blank_dot, 0);
    check(ppu.scanline == 0 && ppu.dot == blank_dot && ppu.oam_address == 1,
          "The partial copy is on the tile byte when blanking begins");
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 72u - ppu.dot, 0);
    check(ppu.oam_address == blank_address && ppu.secondary_oam[0] == 0 && ppu.secondary_oam[1] == blank_tile,
          "An in-flight even write may finish after blanking begins");
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, blank_dot == 66 ? 6u : 4u, 0);
    const uint8_t expected[] = {0, resumed_tile, 0x7a, 0xff};
    check(memcmp(ppu.secondary_oam, expected, sizeof expected) == 0 && ppu.oam_address == 4,
          "Resuming rendering copies the remaining bytes at the retained addresses");
}

static void check_evaluation_wrap(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    for (unsigned int sprite = 0; sprite < 64; ++sprite) {
        write_register(&ppu, 3, (uint8_t)(sprite * 4u));
        write_register(&ppu, 4, sprite < 2 ? 0 : 0xe3);
    }
    write_register(&ppu, 3, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + 205u, 0);
    check(ppu.scanline == 0 && ppu.dot == 205 && ppu.secondary_oam[8] == 0xe3,
          "The last rejected Y remains in secondary OAM after evaluation wraps");
    for (unsigned int i = 0; i < 4; ++i) {
        check(read_register(&ppu, 4) == ((i & 1u) != 0 ? 0xe3 : 0),
              "OAMDATA alternates between primary and retained secondary bytes");
        advance_dots(&ppu, 1, 0);
    }
    check(ppu.secondary_oam[8] == 0xe3, "The alternating reads leave secondary OAM intact");
}

static void check_rejected_misaligned_candidate(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    write_register(&ppu, 3, 1);
    write_register(&ppu, 4, 0x80);
    write_register(&ppu, 3, 4);
    write_register(&ppu, 4, 0x20);
    write_register(&ppu, 4, 0x40);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + 64u, 0);
    write_register(&ppu, 3, 1);
    advance_dots(&ppu, 1, 0);
    check(ppu.scanline == 0 && ppu.dot == 65 && read_register(&ppu, 4) == 0x80,
          "Evaluation starts from the programmed byte even when misaligned");
    advance_dots(&ppu, 1, 0);
    check(ppu.oam_address == 4, "Rejecting the candidate realigns the next address");
    advance_dots(&ppu, 1, 0);
    check(read_register(&ppu, 4) == 0x20, "The next comparison reads the realigned Y byte");
}

static void check_copied_misaligned_candidate(uint8_t x, uint8_t expected_address)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    write_register(&ppu, 3, 4);
    write_register(&ppu, 4, x);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + 64u, 0);
    write_register(&ppu, 3, 1);
    advance_dots(&ppu, 8, 0);
    check(ppu.scanline == 0 && ppu.dot == 72 && ppu.secondary_oam[3] == x &&
          ppu.oam_address == expected_address, "The final copied byte qualifies whether the next address realigns");
}

static void check_control_scroll_boundary(bool before_copy)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 255, 0);
    check(ppu.dot == 256, "The PPUCTRL write starts next to the horizontal copy");
    if (before_copy)
        write_register(&ppu, 0, 1);
    advance_dots(&ppu, 1, 0);
    unsigned int nametable = before_copy ? 0x0400u : 0u;
    check(ppu.dot == 257 && (ppu.v & 0x0400u) == nametable, "Dot 257 copies the previously latched horizontal bit");
    if (!before_copy)
        write_register(&ppu, 0, 1);
    check((ppu.t & 0x0400u) == 0x0400u && (ppu.v & 0x0400u) == nametable,
          "A late PPUCTRL write changes t without changing the completed copy");
    advance_dots(&ppu, 64, 0);
    check(ppu.memory_strobes.latch_address && (ppu.current_access.address & 0x0400u) == nametable,
          "The following nametable fetch uses the horizontal bit selected at dot 257");
}

static void check_sprite_dummy_before_scroll(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    /* The reference fixture spends two six-dot writes preparing its nametable. */
    advance_dots(&ppu, 12, 0);
    address(&ppu, 0x2005);
    write_register(&ppu, 5, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 256u - ppu.dot, 0);
    check((0x2000u | (ppu.v & 0x0fffu)) == 0x2403, "Before the horizontal copy the nametable address is $2403");
    advance_dots(&ppu, 1, 0);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x2403 &&
          (ppu.v & 0x1fu) == 0, "The first sprite dummy address precedes the horizontal copy");
    advance_dots(&ppu, 1, 0);
    check(ppu.memory_strobes.read && ppu.current_access.address == 0x2403,
          "The dummy read uses the latched address");
    advance_dots(&ppu, 1, 0xa5);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == (0x2000u | (ppu.v & 0x0fffu)),
          "The next dummy fetch uses the address after the horizontal copy");
}

static void advance_background_fixture(SdnesPpu *ppu, unsigned int dots)
{
    static const uint8_t chr[8192] = {[0x10] = 0x80, [0x28] = 0x80};
    static const uint8_t nametable[2048] = {[0] = 1, [1] = 2, [0x3c0] = 1};
    for (unsigned int i = 0; i < dots; ++i) {
        uint16_t address_value = ppu->current_access.address;
        uint8_t data = address_value < 0x2000 ? chr[address_value] : nametable[address_value & 0x07ffu];
        advance_dot(ppu, data);
    }
}

static void check_background_fetch_sequence(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    /* The fixture's nametable bytes are in the external driver from power-on. */
    advance_dots(&ppu, 18, 0);
    write_palette(&ppu, 0x3f00, 0x0d);
    write_palette(&ppu, 0x3f05, 0x11);
    write_palette(&ppu, 0x3f06, 0x22);
    write_register(&ppu, 0, 0);
    write_register(&ppu, 5, 0);
    write_register(&ppu, 5, 0);
    write_register(&ppu, 1, 0x0a);
    advance_background_fixture(&ppu, 321u - ppu.dot);
    static const uint16_t addresses[] = {0x2000, 0x23c0, 0x0010, 0x0018};
    for (unsigned int i = 0; i < sizeof addresses / sizeof addresses[0]; ++i) {
        check(ppu.memory_strobes.latch_address && !ppu.memory_strobes.read &&
              ppu.current_access.address == addresses[i], "The background address phase selects the expected byte");
        advance_background_fixture(&ppu, 1);
        check(!ppu.memory_strobes.latch_address && ppu.memory_strobes.read &&
              ppu.current_access.address == addresses[i], "The data strobe follows the corresponding address phase");
        advance_background_fixture(&ppu, 1);
    }
    advance_background_fixture(&ppu, 342u - ppu.dot);
    check(ppu.pixel_valid && ppu.pixel.x == 0 && ppu.pixel.y == 0 && ppu.pixel.color == 0x11,
          "The first tile's low plane selects the first palette entry");
    advance_background_fixture(&ppu, 1);
    check(ppu.pixel_valid && ppu.pixel.x == 1 && ppu.pixel.color == 0x0d,
          "The next transparent pixel selects the backdrop");
    advance_background_fixture(&ppu, 7);
    check(ppu.pixel_valid && ppu.pixel.x == 8 && ppu.pixel.color == 0x22,
          "The next tile's high plane selects the second palette entry");
}

static void check_control_pattern_boundary(bool before_fetch)
{
    SdnesPpu ppu;
    static const uint8_t chr[8192] = {[0] = 0x5a, [0x1000] = 0xa5};
    start_warm(&ppu);
    write_register(&ppu, 1, 0x08);
    advance_sprite_dots(&ppu, 323, chr);
    check(ppu.dot == 324, "The PPUCTRL write starts next to the pattern address phase");
    if (before_fetch)
        write_register(&ppu, 0, 0x10);
    advance_sprite_dots(&ppu, 1, chr);
    uint16_t expected = before_fetch ? 0x1000 : 0;
    check(ppu.dot == 325 && ppu.memory_strobes.latch_address && ppu.current_access.address == expected,
          "Dot 325 selects the pattern bank while latching the address");
    if (!before_fetch)
        write_register(&ppu, 0, 0x10);
    advance_sprite_dots(&ppu, 1, chr);
    check(ppu.memory_strobes.read && ppu.current_access.address == expected,
          "The read strobe retains its address after a late control write");
    advance_sprite_dots(&ppu, 1, chr);
    check(ppu.background.fetched_low == (before_fetch ? 0xa5 : 0x5a),
          "The fetched tile byte comes from the bank selected at the address phase");
}

static void start_cpu_after_ppu(SdnesBoard *board)
{
    SdnesPpu *ppu = &board->ppu;
    board->master_transition = ppu->master_transition;
    sdnes_bus_set_chip(&board->ppu_ad, sdnes_ppu_publish_memory(ppu));
    if (ppu->memory_strobes.read)
        sdnes_bus_set_external(&board->ppu_ad, 0);
    sdnes_bus_resolve(&board->ppu_ad, 0);
    board->ppu_address = ppu->current_access.address;
    board->reset.released = true;
    sdnes_rp2a03_apply_reset(&board->cpu, true);
    sdnes_bus_set_chip(&board->cpu_data, sdnes_rp2a03_publish_cycle(&board->cpu, true));
}

static void check_board_control_write(unsigned int write_data_dot, unsigned int boundary_dot,
                                      uint8_t value, unsigned int expected_address_bit)
{
    enum { HEADER = 16, PRG = 16384, CHR = 8192 };
    uint8_t image[HEADER + PRG + CHR] = {0x4e, 0x45, 0x53, 0x1a, 1, 1, 1};
    const uint8_t program[] = {0xa9, value, 0x8d, 0x00, 0x20, 0x4c, 0x05, 0x80};
    memcpy(image + HEADER, program, sizeof program);
    image[HEADER + 0x3ffd] = 0x80;
    SdnesCartridge *cartridge = NULL;
    SdnesBoard board;
    check(sdnes_cartridge_load(image, sizeof image, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_board_power(&board, cartridge, 0, true), "Power on the PPUCTRL boundary fixture");

    /* Start the CPU after the PPU warms up, at the same relative phase as the inherited fixture. */
    SdnesPpu *ppu = &board.ppu;
    start_warm(ppu);
    write_register(ppu, 1, 0x08);
    advance_dots(ppu, 341u + write_data_dot - 38u, 0);
    start_cpu_after_ppu(&board);

    bool saw_boundary = false;
    bool saw_write = false;
    bool closed = false;
    for (unsigned int edge = 0; edge < 340; ++edge) {
        if (!sdnes_board_advance(&board, 1)) {
            fprintf(stderr, "PPUCTRL boundary fixture failed at dot %u, phase %u, fault %d\n",
                    ppu->dot, board.cpu.cycle_phase, (int)board.fault.kind);
            exit(EXIT_FAILURE);
        }
        bool selected = board.cpu_selection == SDNES_CPU_MEMORY_PPU;
        if (!saw_write && selected && board.cpu.external_address == 0x2000 && !board.cpu.external_read &&
            board.cpu_data.sample.driven == UINT8_MAX) {
            check(ppu->dot == write_data_dot && board.cpu.cycle_phase == 12 && ppu->control == value,
                  "The CPU drives the new PPUCTRL byte at phase 12 on the specified raster dot");
            saw_write = true;
        }
        if (!saw_boundary && ppu->dot == boundary_dot) {
            unsigned int address_bit = boundary_dot == 257 ? ppu->v & 0x0400u : board.ppu_address & 0x1000u;
            check(address_bit == expected_address_bit, "The board resolves the address from the expected write order");
            saw_boundary = true;
        }
        if (saw_write && !selected) {
            check(board.cpu.cycle_phase == 0 && saw_boundary, "The selected write closes at the next CPU boundary");
            closed = true;
            break;
        }
    }
    check(saw_boundary && saw_write && closed, "The production board scheduler reaches all three observed events");
    sdnes_cartridge_free(cartridge);
}

static void advance_board_to_dot(SdnesBoard *board, unsigned int dot)
{
    for (unsigned int edge = 0; board->ppu.dot < dot && edge < 341u * 8u; ++edge)
        check(sdnes_board_advance(board, 1), "The PPUDATA overlap fixture must settle without a bus fault");
    check(board->ppu.scanline == 0 && board->ppu.dot == dot, "The scheduler reaches the observed overlap dot");
}

static void check_renderer_ppudata(unsigned int close_dot)
{
    enum { HEADER = 16, PRG = 16384, CHR = 8192 };
    uint8_t image[HEADER + PRG + CHR] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    static const uint8_t program[] = {0xad, 0x07, 0x20, 0x4c, 0x03, 0x80}; /* LDA $2007; JMP $8003 */
    memcpy(image + HEADER, program, sizeof program);
    image[HEADER + 0x3ffd] = 0x80;
    image[HEADER + PRG] = 0xa5;
    image[HEADER + PRG + 0xff] = 0x80;
    SdnesCartridge *cartridge = NULL;
    SdnesBoard board;
    check(sdnes_cartridge_load(image, sizeof image, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_board_power(&board, cartridge, 0, true), "Power on the renderer and PPUDATA overlap fixture");
    SdnesPpu *ppu = &board.ppu;
    start_warm(ppu);

    board.ciram.bytes[0x3c7] = 0xff;
    board.ciram.bytes[0x3ff] = 0x5a;
    advance_dots(ppu, 12, 0); /* The reference fixture spends this time on two nametable writes. */
    write_register(ppu, 5, 0);
    write_register(ppu, 5, 0);
    write_register(ppu, 1, 0x0a);
    /* Reset and LDA absolute together consume eleven CPU cycles before the read closes. */
    advance_dots(ppu, 341u - ppu->dot + close_dot - 33u, 0);
    start_cpu_after_ppu(&board);

    advance_board_to_dot(&board, close_dot);
    check(board.cpu.cpu.a == 0 && ppu->rendering_read_strobe_dots != 0,
          "The CPU reads the old buffer and releases the rendering-time PPUDATA access");
    bool immediate_overlap = close_dot == 225;
    advance_board_to_dot(&board, 228);
    check(ppu->memory_strobes.read &&
          board.ppu_address == (immediate_overlap ? 0x23c7 : 0x23ff) &&
          board.ppu_ad.sample.value == (immediate_overlap ? 0xff : 0x5a),
          "The attribute data exhibits the renderer and CPU strobe order on the same bus");

    advance_board_to_dot(&board, 229);
    uint16_t pattern_address = immediate_overlap ? 0x00ff : 0x0000;
    check(ppu->memory_strobes.latch_address && ppu->memory_strobes.read == immediate_overlap &&
          board.ppu_address == pattern_address, "ALE captures the hybrid or ordinary pattern address");
    if (immediate_overlap)
        check(board.ppu_overlap_capture_transition == board.master_transition,
              "The overlapping address was captured on this transition");
    for (unsigned int i = 0; i < 7; ++i) {
        check(sdnes_board_advance(&board, 1) && board.ppu_address == pattern_address,
              "The address stays latched through the remaining transitions of the dot");
    }
    advance_board_to_dot(&board, 230);
    uint8_t pattern = immediate_overlap ? 0x80 : 0xa5;
    check(!ppu->memory_strobes.latch_address && ppu->memory_strobes.read && board.ppu_ad.sample.value == pattern,
          "The shared AD bus delivers the selected CHR byte on the data strobe");
    advance_board_to_dot(&board, 231);
    check(ppu->vram_read_buffer == pattern, "The refill buffer receives the selected CHR byte");
    sdnes_cartridge_free(cartridge);
}

static void check_pre_render_resume(bool shortened_frame, bool resume_at_fetch)
{
    SdnesPpu ppu;
    static const uint8_t chr[8192] = {[0x15] = 0xc0};
    start_sprite_fixture(&ppu, 8, 0, 0, false);
    for (unsigned int i = 0; i <= 2u * 262u * 341u; ++i) {
        if (ppu.scanline == 0 && ppu.dot == 0 && ppu.odd_frame == shortened_frame)
            break;
        advance_dots(&ppu, 1, 0);
    }
    check(ppu.scanline == 0 && ppu.dot == 0 && ppu.odd_frame == shortened_frame,
          "Begin evaluation on the selected frame parity");
    write_register(&ppu, 1, 0x14);
    advance_sprite_dots(&ppu, 256, chr);
    check(ppu.secondary_oam[1] == 1, "Evaluation copies tile 1 to secondary OAM");
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 261u * 341u - (resume_at_fetch ? 0u : 1u), 0);
    check(ppu.scanline == 261 && ppu.dot == (resume_at_fetch ? 256u : 255u) &&
          ppu.odd_frame == shortened_frame, "Resume relative to the first pre-render fetch");
    write_register(&ppu, 3, 4);
    write_register(&ppu, 1, 0x14);
    advance_sprite_dots(&ppu, 261u - ppu.dot, chr);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x0015,
          "The modeled pre-render comparison selects the retained secondary Y and tile");
    advance_sprite_dots(&ppu, 1, chr);
    check(ppu.memory_strobes.read && ppu.current_access.address == 0x0015,
          "The low-plane data phase retains the selected row");
    advance_sprite_dots(&ppu, 1, chr);
    check(ppu.memory_strobes.latch_address && ppu.current_access.address == 0x001d,
          "The high-plane fetch follows in the same retained row");
    for (unsigned int i = 0; i < 341 && ppu.scanline == 261; ++i)
        advance_sprite_dots(&ppu, 1, chr);
    check(ppu.scanline == 0 && ppu.dot == 0, "Reach the first visible scanline");
    uint8_t pixels[16];
    unsigned int count = 0;
    for (unsigned int i = 0; i < 16; ++i) {
        advance_sprite_dots(&ppu, 1, chr);
        if (ppu.pixel_valid && ppu.pixel.color == 0x25)
            pixels[count++] = ppu.pixel.x;
    }
    check(count == 2 && pixels[0] == (shortened_frame ? 0 : 8) && pixels[1] == 9,
          "The modeled even and shortened frames display the expected first pair of sprite pixels");
}

static void check_oam_address_at_sprite_idle(void)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    write_register(&ppu, 3, 0x29);
    write_register(&ppu, 4, 0xa5);
    write_register(&ppu, 3, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + 310u, 0);
    write_register(&ppu, 3, 0x29);
    advance_dots(&ppu, 1, 0);
    check(ppu.scanline == 0 && ppu.dot == 311 && ppu.oam_address == 0,
          "During sprite fetch the next dot clears the written OAM address");
    advance_dots(&ppu, 14, 0);
    uint8_t preceding_oam[256];
    memcpy(preceding_oam, ppu.primary_oam, sizeof preceding_oam);
    write_register(&ppu, 3, 0x29);
    advance_dots(&ppu, 341u - 325u + 65u, 0);
    check(ppu.scanline == 1 && ppu.dot == 65 && ppu.oam_address == 0x29 &&
          read_register(&ppu, 4) == 0xa5 && memcmp(ppu.primary_oam, preceding_oam, sizeof preceding_oam) == 0,
          "An idle OAMADDR write seeds the next evaluation without modifying primary OAM");
}

static void check_oam_cpu_write_sources(void)
{
    enum { HEADER = 16, PRG = 16384, CHR = 8192 };
    uint8_t image[HEADER + PRG + CHR] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    static const uint8_t program[] = {0xa9, 0x10, 0x8d, 3, 0x20, 0x4c, 5, 0x80};
    memcpy(image + HEADER, program, sizeof program);
    image[HEADER + 0x3ffd] = 0x80;
    SdnesCartridge *cartridge = NULL;
    SdnesBoard board;
    check(sdnes_cartridge_load(image, sizeof image, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_board_power(&board, cartridge, 0, true), "Power on the CPU OAMADDR fixture");
    SdnesPpu *ppu = &board.ppu;
    start_warm(ppu);
    write_register(ppu, 3, 0x40);
    write_register(ppu, 2, 0x30);
    start_cpu_after_ppu(&board);
    bool selected = false;
    bool saw_data = false;
    bool closed = false;
    for (unsigned int i = 0; i < 512; ++i) {
        check(sdnes_board_advance(&board, 1), "The CPU OAMADDR fixture must settle without a bus fault");
        if (board.cpu.external_address == 0x2003 && !board.cpu.external_read &&
            board.cpu_selection == SDNES_CPU_MEMORY_PPU) {
            SdnesBusSample bus = board.cpu_data.sample;
            if (!selected) {
                check(ppu->oam_address == 0x40 && sdnes_ppu_read_io_latch(ppu) == 0x30 &&
                      bus.value == 0x20 && bus.driven == 0,
                      "The address, PPU I/O latch, and retained CPU byte differ at select");
                selected = true;
            }
            if (bus.driven == UINT8_MAX) {
                check(bus.value == 0x10 && ppu->oam_address == 0x40,
                      "During the selected write the driven data has yet to replace OAMADDR");
                saw_data = true;
            }
        } else if (saw_data) {
            check(ppu->oam_address == 0x10, "The OAMADDR write closes on the driven CPU byte");
            closed = true;
            break;
        }
    }
    check(closed, "The fixture observed the complete selected write");
    sdnes_cartridge_free(cartridge);
}

static void check_resumed_attribute_latch(void)
{
    SdnesPpu ppu;
    static const uint8_t sprite[] = {0, 5, 0, 0x20};
    start_warm(&ppu);
    write_register(&ppu, 3, 0);
    for (unsigned int i = 0; i < sizeof sprite; ++i)
        write_register(&ppu, 4, sprite[i]);
    write_register(&ppu, 3, 0x0a);
    write_register(&ppu, 4, 0x80);
    write_register(&ppu, 3, 0);
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 341u - ppu.dot + 257u, 0);
    write_register(&ppu, 1, 0);
    write_register(&ppu, 3, 0x0a);
    advance_dots(&ppu, 1, 0);
    check(read_register(&ppu, 4) == 0x80, "Blanking selects the primary OAM attribute byte");
    write_register(&ppu, 1, 0x08);
    advance_dots(&ppu, 1, 0);
    check(read_register(&ppu, 4) == 5, "Resumed rendering selects the retained secondary tile");
    advance_dots(&ppu, 2, 0);
    check(ppu.scanline == 0 && ppu.dot == 261 && ppu.memory_strobes.latch_address &&
          (ppu.current_access.address & 7u) == 7, "The previously latched attribute still flips the first pattern row");
}

static void check_render_disable_first_dma_byte(unsigned int cpu_start_dot, unsigned int primary_advance)
{
    enum { HEADER = 16, PRG = 16384, CHR = 8192 };
    uint8_t image[HEADER + PRG + CHR] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    static const uint8_t program[] = {
        0xa9, 0, 0x8d, 1, 0x20,   /* Disable rendering. */
        0xa9, 0x82, 0x8d, 0x14, 0x40, /* Start OAM DMA. */
        0x4c, 0x0a, 0x80
    };
    memcpy(image + HEADER, program, sizeof program);
    image[HEADER + 0x200] = 0xa5;
    image[HEADER + 0x3ffd] = 0x80;
    SdnesCartridge *cartridge = NULL;
    SdnesBoard board;
    check(sdnes_cartridge_load(image, sizeof image, &cartridge) == SDNES_CARTRIDGE_OK &&
          sdnes_board_power(&board, cartridge, 0, true), "Power on the render-disable DMA fixture");
    SdnesPpu *ppu = &board.ppu;
    start_warm(ppu);
    for (unsigned int sprite = 0; sprite < 64; ++sprite) {
        write_register(ppu, 3, (uint8_t)(sprite * 4u));
        write_register(ppu, 4, 0xff);
    }
    write_register(ppu, 3, 0);
    write_register(ppu, 1, 0x08);
    advance_dots(ppu, 341u - ppu->dot + cpu_start_dot, 0);
    start_cpu_after_ppu(&board);

    uint8_t preceding_address = ppu->oam_address;
    for (unsigned int edge = 0; edge < 1200 && ppu->rendering_enabled; ++edge) {
        preceding_address = ppu->oam_address;
        check(sdnes_board_advance(&board, 1), "The board settles through the CPU render-disable write");
    }
    uint8_t first_destination = (uint8_t)(preceding_address + primary_advance);
    check(!ppu->rendering_enabled && (ppu->dot >= 65 && ppu->dot <= 256) == (primary_advance != 0) &&
          ppu->oam_address == first_destination, "Render disable advances OAMADDR by the reference amount");
    uint8_t first_data = (first_destination & 3u) == 2 ? 0xa1 : 0xa5;
    check(ppu->primary_oam[first_destination] != first_data, "The first DMA write has yet to arrive");
    for (unsigned int edge = 0; edge < 1200 && ppu->primary_oam[first_destination] != first_data; ++edge)
        check(sdnes_board_advance(&board, 1), "The board settles through the first DMA write");
    check(ppu->primary_oam[first_destination] == first_data &&
          ppu->oam_address == (uint8_t)(first_destination + 1u),
          "The first DMA byte lands at the OAM address left by render disable");
    sdnes_cartridge_free(cartridge);
}

static void check_skipped_tile_reload_pixels(unsigned int blank_dot)
{
    SdnesPpu ppu;
    start_warm(&ppu);
    write_palette(&ppu, 0x3f00, 0x0f);
    write_palette(&ppu, 0x3f02, 0x22);
    address(&ppu, 0);
    advance_dots(&ppu, 341u - ppu.dot, 0);
    write_register(&ppu, 1, 0x0a);
    advance_dots(&ppu, blank_dot - 2u, 0);
    write_register(&ppu, 1, 0);
    advance_dots(&ppu, 1, 0);
    write_register(&ppu, 1, 0x0a);
    unsigned int exposed = 0;
    for (unsigned int dot = blank_dot; dot <= 26; ++dot) {
        advance_dots(&ppu, 1, 0);
        if (ppu.pixel_valid && ppu.pixel.color == 0x22) {
            check(ppu.pixel.x == 17u + exposed, "The exposed high-plane pixels begin at X=17");
            ++exposed;
        }
    }
    check(exposed == (blank_dot == 8 ? 7u : 0u), "Only the later blank exposes the seven shifted-in high bits");
}

int main(void)
{
    for (unsigned int offset = 0; offset <= 6; offset += 2) {
        check_vblank(offset);
        check_oam_writes(offset);
    }
    check_port_memory();
    check_control_latch();
    check_idle_address();
    check_terminal_scroll(false);
    check_terminal_scroll(true);
    check_final_dummy_fetch(false);
    check_final_dummy_fetch(true);
    check_background_reload(6, 0);
    check_background_reload(7, 0x007f);
    check_background_reload(8, 0x007f);
    check_rendering_write();
    check_scroll_copy(253, 0x2206);
    check_scroll_copy(254, 0x240f);
    check_blanked_color();
    check_sprite_pixel(0, 0, 0x1e, 0x25, true, false);
    check_sprite_pixel(0, 0x20, 0x1e, 0x11, true, false);
    check_sprite_pixel(0, 0, 0x18, 0x0f, false, false);
    check_sprite_pixel(0, 0, 0x1c, 0x25, false, false);
    check_sprite_pixel(254, 0, 0x1e, 0x25, true, false);
    check_sprite_pixel(255, 0, 0x1e, 0x25, false, false);
    check_sprite_pixel(8, 0x20, 0x1e, 0x11, true, true);
    check_flipped_tall_sprite();
    check_oam_evaluation();
    check_secondary_address_retention(267, 0);
    check_secondary_address_retention(268, 0x81);
    check_secondary_full(false);
    check_secondary_full(true);
    check_frozen_sprite_y();
    check_sprite_countdown(338, 16);
    check_sprite_countdown(340, 128);
    check_sprite_fetch_abort(false);
    check_sprite_fetch_abort(true);
    check_pre_render_oam_handoff(8, 4);
    check_pre_render_oam_handoff(88, 4);
    check_pre_render_oam_handoff(263, 3);
    check_pre_render_oam_handoff(323, 0);
    check_stale_pre_render_sprite();
    check_partial_sprite_copy(66, 2, 0xff, 0xe3);
    check_partial_sprite_copy(67, 3, 0x35, 0x35);
    check_evaluation_wrap();
    check_rejected_misaligned_candidate();
    check_copied_misaligned_candidate(0, 5);
    check_copied_misaligned_candidate(0x40, 4);
    check_control_scroll_boundary(false);
    check_control_scroll_boundary(true);
    check_sprite_dummy_before_scroll();
    check_background_fetch_sequence();
    check_control_pattern_boundary(false);
    check_control_pattern_boundary(true);
    check_board_control_write(256, 257, 0x01, 0x0400);
    check_board_control_write(257, 257, 0x01, 0);
    check_board_control_write(324, 325, 0x10, 0x1000);
    check_board_control_write(325, 325, 0x10, 0);
    check_renderer_ppudata(225);
    check_renderer_ppudata(226);
    check_pre_render_resume(false, false);
    check_pre_render_resume(true, false);
    check_pre_render_resume(false, true);
    check_pre_render_resume(true, true);
    check_oam_address_at_sprite_idle();
    check_oam_cpu_write_sources();
    check_resumed_attribute_latch();
    check_render_disable_first_dma_byte(164, 1);
    check_render_disable_first_dma_byte(165, 5);
    check_render_disable_first_dma_byte(288, 0);
    check_skipped_tile_reload_pixels(7);
    check_skipped_tile_reload_pixels(8);
    return EXIT_SUCCESS;
}
