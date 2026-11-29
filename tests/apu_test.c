#include "apu.h"

#include <stdio.h>
#include <stdlib.h>

static void check(bool pass, const char *description)
{
    if (!pass) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static void advance(SdnesApu *apu, unsigned int *age, unsigned int end)
{
    while (*age < end) {
        ++*age;
        sdnes_apu_clock(apu, (*age & 1u) == 0);
    }
}

static void check_frame_restart(bool write_on_get)
{
    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_release_reset(&apu, true);
    sdnes_apu_write(&apu, 0x4015, 1, write_on_get);
    sdnes_apu_write(&apu, 0x4003, 0, write_on_get);
    sdnes_apu_write(&apu, 0x4017, 0x80, write_on_get);
    unsigned int delay = write_on_get ? 4u : 3u;
    for (unsigned int elapsed = 1; elapsed < delay; ++elapsed) {
        sdnes_apu_clock(&apu, write_on_get == ((elapsed & 1u) == 0));
        check(!apu.five_step_mode && apu.pulse[0].length.count == 10,
              "Old frame mode persists to the second GET after $4017");
    }
    sdnes_apu_clock(&apu, true);
    check(apu.five_step_mode && apu.frame_age == 0 && apu.pulse[0].length.count == 9,
          "Five-step restart produces the immediate half-frame clock");
}

static void check_frame_clocks(bool five_step)
{
    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_write(&apu, 0x4017, five_step ? 0xc0 : 0x40, false);
    sdnes_apu_assert_reset(&apu);
    sdnes_apu_release_reset(&apu, true);
    sdnes_apu_write(&apu, 0x4015, 4, true);
    sdnes_apu_write(&apu, 0x4008, 5, true);
    sdnes_apu_write(&apu, 0x400b, 0x18, true);
    unsigned int last_half = five_step ? 37281u : 29829u;
    const struct { unsigned int age; uint8_t length; uint8_t linear; } checkpoints[] = {
        {7456, 2, 0}, {7457, 2, 5}, {14912, 2, 5}, {14913, 1, 4},
        {22370, 1, 4}, {22371, 1, 3}, {last_half - 1u, 1, 3}, {last_half, 0, 2},
        {last_half + 1u, 0, 2}, {last_half + 7457u, 0, 2}, {last_half + 7458u, 0, 1}
    };
    unsigned int elapsed = 0;
    for (size_t i = 0; i < sizeof checkpoints / sizeof checkpoints[0]; ++i) {
        advance(&apu, &elapsed, checkpoints[i].age);
        check(apu.triangle.length.count == checkpoints[i].length &&
              apu.triangle.linear_count == checkpoints[i].linear,
              "Triangle length and linear count at an NTSC sequencer boundary");
        if (elapsed == last_half + 1u)
            check(apu.frame_age == 0, "Frame sequencer wraps at the specified cycle");
    }
}

static void check_frame_irq(void)
{
    for (unsigned int read_cycle = 29831; read_cycle <= 29832; ++read_cycle) {
        SdnesApu apu;
        sdnes_apu_power(&apu);
        sdnes_apu_release_reset(&apu, true);
        unsigned int age = 0;
        advance(&apu, &age, read_cycle);
        check(apu.frame_interrupt_requested, "Frame IRQ asserts outside the inhibit mode");
        check((sdnes_apu_read_status(&apu, 0x20) & 0x60u) == 0x60u,
              "$4015 reads frame status and retains internal bit 5");
        check(!apu.frame_interrupt_requested && apu.frame_interrupt_status,
              "$4015 clears the request before it clears the readable bit");
        if ((read_cycle & 1u) == 0) {
            sdnes_apu_clock(&apu, false);
            check(apu.frame_interrupt_status, "PUT leaves the acknowledged status visible");
        }
        sdnes_apu_clock(&apu, true);
        check(!apu.frame_interrupt_status, "Following GET clears acknowledged status");
    }

    for (unsigned int end = 29827; end <= 29830; ++end) {
        SdnesApu apu;
        sdnes_apu_power(&apu);
        sdnes_apu_write(&apu, 0x4017, 0x40, false);
        sdnes_apu_assert_reset(&apu);
        sdnes_apu_release_reset(&apu, true);
        for (unsigned int age = 1; age <= end; ++age) {
            sdnes_apu_clock(&apu, (age & 1u) == 0);
            check(!apu.frame_interrupt_requested, "Inhibit suppresses the CPU IRQ request");
        }
        bool visible = (sdnes_apu_read_status(&apu, 0) & 0x40u) != 0;
        check(visible == (end == 29828 || end == 29829), "Inhibited IRQ status assertion window");
    }

    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_release_reset(&apu, true);
    unsigned int age = 0;
    advance(&apu, &age, 29832);
    sdnes_apu_write(&apu, 0x4017, 0x80, true);
    advance(&apu, &age, 29836);
    check(apu.five_step_mode && apu.frame_interrupt_status,
          "Selecting five-step mode without inhibit preserves an earlier assertion");
}

static void check_shared_half_frame(bool write_on_get)
{
    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_release_reset(&apu, true);
    sdnes_apu_write(&apu, 0x4015, 5, true);
    sdnes_apu_write(&apu, 0x4003, 0, true);
    sdnes_apu_write(&apu, 0x4008, 5, true);
    sdnes_apu_write(&apu, 0x400b, 0, true);
    unsigned int age = 0;
    advance(&apu, &age, write_on_get ? 14910u : 14911u);
    sdnes_apu_write(&apu, 0x4017, 0x80, write_on_get);
    advance(&apu, &age, 14913);
    check(!apu.five_step_mode && apu.pulse[0].length.count == 9 &&
          apu.triangle.linear_count == 4, "Ordinary half frame precedes restart");
    sdnes_apu_clock(&apu, true);
    check(apu.five_step_mode && apu.frame_age == 0 && apu.pulse[0].length.count == 9 &&
          apu.triangle.linear_count == 4, "Restart shares ongoing half-frame pulse");
}

static void check_length_collisions(void)
{
    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_write(&apu, 0x4015, 1, true);
    sdnes_apu_write(&apu, 0x4003, 0x18, true);
    unsigned int age = 0;
    advance(&apu, &age, 29828);
    check(apu.pulse[0].length.count == 1, "First half-frame reduced length");
    sdnes_apu_write(&apu, 0x4000, 0x20, true);
    sdnes_apu_write(&apu, 0x4003, 0, true);
    sdnes_apu_clock(&apu, false);
    check(apu.pulse[0].length.halted && apu.pulse[0].length.count == 0,
          "Old halt and real decrement take priority over a coincident reload");
    sdnes_apu_write(&apu, 0x4003, 0, true);
    sdnes_apu_clock(&apu, true);
    check(apu.pulse[0].length.count == 10, "A later reload applies");
    sdnes_apu_write(&apu, 0x4015, 0, true);
    check(apu.pulse[0].length.count == 0, "Channel disable clears length immediately");
}

static void check_pulse(void)
{
    const uint16_t periods[] = {7, 8, 0x0555, 0x0556};
    const uint8_t levels[] = {0, 12, 12, 0};
    for (size_t i = 0; i < sizeof periods / sizeof periods[0]; ++i) {
        SdnesApu apu;
        sdnes_apu_power(&apu);
        sdnes_apu_write(&apu, 0x4015, 1, true);
        sdnes_apu_write(&apu, 0x4000, 0x1c, true);
        sdnes_apu_write(&apu, 0x4001, 0x01, true);
        sdnes_apu_write(&apu, 0x4002, (uint8_t)periods[i], true);
        sdnes_apu_write(&apu, 0x4003, (uint8_t)(periods[i] >> 8), true);
        sdnes_apu_clock(&apu, false);
        check(sdnes_apu_levels(&apu).pulse1 == 0, "Initial pulse duty step stays low through PUT");
        sdnes_apu_clock(&apu, true);
        check(apu.pulse[0].duty_position == 7 && apu.pulse[0].timer == periods[i] &&
              sdnes_apu_levels(&apu).pulse1 == levels[i], "Pulse output applies sweep mute thresholds");
        sdnes_apu_write(&apu, 0x4003, (uint8_t)(periods[i] >> 8), true);
        check(apu.pulse[0].duty_position == 0 && apu.pulse[0].timer == periods[i],
              "Pulse high timer write resets duty without resetting the divider");
    }
    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_write(&apu, 0x4002, 20, true);
    sdnes_apu_write(&apu, 0x4006, 20, true);
    sdnes_apu_write(&apu, 0x4001, 0x89, true);
    sdnes_apu_write(&apu, 0x4005, 0x89, true);
    unsigned int age = 0;
    advance(&apu, &age, 14913);
    check(apu.pulse[0].period == 9 && apu.pulse[1].period == 10,
          "Negated sweep uses each pulse channel's hardware carry");
}

static void check_gated_dacs(void)
{
    SdnesApu apu;
    sdnes_apu_power(&apu);
    sdnes_apu_write(&apu, 0x4015, 4, true);
    sdnes_apu_write(&apu, 0x4008, 1, true);
    sdnes_apu_write(&apu, 0x400a, 1, true);
    sdnes_apu_write(&apu, 0x400b, 0, true);
    unsigned int age = 0;
    advance(&apu, &age, 7456);
    check(sdnes_apu_levels(&apu).triangle == 15, "Closed linear gate holds the initial DAC");
    advance(&apu, &age, 7457);
    check(sdnes_apu_levels(&apu).triangle == 14, "Quarter frame opens the linear gate at reload");
    sdnes_apu_write(&apu, 0x4015, 0, true);
    advance(&apu, &age, 7459);
    check(apu.triangle.linear_count == 1 && sdnes_apu_levels(&apu).triangle == 14,
          "Closing the triangle length gate holds the DAC");
    sdnes_apu_write(&apu, 0x4015, 4, true);
    sdnes_apu_write(&apu, 0x400b, 0, true);
    advance(&apu, &age, 7460);
    check(sdnes_apu_levels(&apu).triangle == 14, "Gate reopen waits for timer reload");
    advance(&apu, &age, 7461);
    check(sdnes_apu_levels(&apu).triangle == 13, "Triangle advances after reload");

    for (unsigned int short_mode = 0; short_mode <= 1; ++short_mode) {
        sdnes_apu_power(&apu);
        sdnes_apu_write(&apu, 0x400e, short_mode != 0 ? 0x80 : 0, true);
        age = 0;
        advance(&apu, &age, 2);
        check(apu.noise.shift_register == 1, "Noise's first GET counts down its divider");
        advance(&apu, &age, 40);
        check(apu.noise.shift_register == (short_mode != 0 ? 0x4020 : 0x0020),
              "Noise feedback tap and period select distinct sequences");
    }
}

static void clock_dmc(SdnesDmc *dmc, unsigned int cycles)
{
    for (unsigned int elapsed = 0; elapsed < cycles; ++elapsed)
        sdnes_dmc_clock(dmc);
}

static void check_dmc_reader(void)
{
    SdnesDmc dmc;
    sdnes_dmc_power(&dmc);
    sdnes_dmc_write(&dmc, 0x4012, 0xff);
    sdnes_dmc_write(&dmc, 0x4013, 4);
    sdnes_dmc_write(&dmc, 0x4010, 0x8f);
    sdnes_dmc_enable(&dmc, true, true);
    for (unsigned int count = 0; count < 64; ++count)
        sdnes_dmc_fetch(&dmc, 0);
    check(dmc.reader_address == 0x8000 && dmc.bytes_remaining == 1 &&
          !dmc.interrupt_requested, "DMC sample address wraps from $FFFF to $8000");
    sdnes_dmc_fetch(&dmc, 1);
    check(dmc.bytes_remaining == 0 && dmc.interrupt_requested && dmc.buffer_full,
          "Terminal fetch raises IRQ before buffered playback finishes");
    clock_dmc(&dmc, 428 + 8 * 54);
    check(dmc.level == 2 && !dmc.buffer_full, "Buffered sample plays after terminal IRQ");
    sdnes_dmc_write(&dmc, 0x4010, 0);
    check(!dmc.interrupt_requested, "Disabling DMC IRQ clears the request");
}

static void check_dmc_output(void)
{
    SdnesDmc dmc;
    sdnes_dmc_power(&dmc);
    sdnes_dmc_write(&dmc, 0x4010, 0x0f);
    sdnes_dmc_enable(&dmc, true, true);
    sdnes_dmc_fetch(&dmc, 3);
    clock_dmc(&dmc, 428 + 8 * 54 - 1);
    check(dmc.bits_remaining == 8, "DMC holds bit count until timer expiry");
    sdnes_dmc_write(&dmc, 0x4011, 0xa4);
    sdnes_dmc_clock(&dmc);
    check(dmc.level == 0x24 && dmc.bits_remaining == 7,
          "Direct DAC load wins while the concurrent timer still shifts");
    clock_dmc(&dmc, 54);
    check(dmc.level == 0x26, "Following DMC delta uses the loaded DAC level");
    sdnes_dmc_write(&dmc, 0x4011, 0x37);
    sdnes_dmc_clock(&dmc);
    sdnes_dmc_reset(&dmc);
    check(dmc.level == 1 && dmc.bytes_remaining == 0 && !dmc.buffer_full,
          "DMC warm reset clears the reader and keeps DAC bit zero");
}

static void check_dmc_abort(void)
{
    for (unsigned int remaining = 1; remaining <= 3; ++remaining) {
        SdnesDmc dmc;
        sdnes_dmc_power(&dmc);
        sdnes_dmc_write(&dmc, 0x4010, 0x0f);
        sdnes_dmc_enable(&dmc, true, true);
        clock_dmc(&dmc, 428 + 7 * 54 - remaining);
        sdnes_dmc_fetch(&dmc, 0xff);
        clock_dmc(&dmc, remaining);
        check(dmc.bytes_remaining == 0 &&
              dmc.halt_request == (remaining == 2 ? DMC_HALT_ABORTED_RELOAD : DMC_HALT_NONE),
              "Terminal DMC fetch causes a halt only inside the early RP2A03G abort window");
    }

    SdnesDmc dmc;
    sdnes_dmc_power(&dmc);
    sdnes_dmc_write(&dmc, 0x4010, 0x0f);
    sdnes_dmc_write(&dmc, 0x4013, 1);
    sdnes_dmc_enable(&dmc, true, true);
    sdnes_dmc_fetch(&dmc, 0xff);
    clock_dmc(&dmc, 428 + 7 * 54 - 2);
    check(dmc.bytes_remaining == 16, "First fetch leaves a sixteen-byte sample tail");
    sdnes_dmc_enable(&dmc, false, false);
    sdnes_dmc_clock(&dmc);
    check(dmc.halt_request == DMC_HALT_NONE, "PUT stop waits two boundaries");
    sdnes_dmc_clock(&dmc);
    check(dmc.halt_request == DMC_HALT_ABORTED_RELOAD && dmc.bytes_remaining == 0,
          "Stop concurrent with reload aborts the fetch");
    clock_dmc(&dmc, 54);
    check(dmc.level == 2, "Reader stop leaves the output shifter intact");
}

int main(void)
{
    check_frame_restart(false);
    check_frame_restart(true);
    check_frame_clocks(false);
    check_frame_clocks(true);
    check_frame_irq();
    check_shared_half_frame(false);
    check_shared_half_frame(true);
    check_length_collisions();
    check_pulse();
    check_gated_dacs();
    check_dmc_reader();
    check_dmc_output();
    check_dmc_abort();
    return EXIT_SUCCESS;
}
