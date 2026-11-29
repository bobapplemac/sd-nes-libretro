#include "ppu.h"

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

static void check_sprite_pixel(uint8_t x, uint8_t attributes, uint8_t mask,
                               uint8_t color, bool hit, bool overlap)
{
    SdnesPpu ppu;
    uint8_t chr[8192] = {0};
    memset(chr, 0xff, 8); /* Opaque background tile zero. */
    chr[0x10] = 0x80;
    start_warm(&ppu);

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
    load_primary_oam(&ppu, oam);
    write_palette(&ppu, 0x3f00, 0x0f);
    write_palette(&ppu, 0x3f01, 0x11);
    write_palette(&ppu, 0x3f11, 0x25);
    write_palette(&ppu, 0x3f15, 0x35);
    write_register(&ppu, 5, 0);
    write_register(&ppu, 5, 0);
    write_register(&ppu, 1, mask);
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
    return EXIT_SUCCESS;
}
