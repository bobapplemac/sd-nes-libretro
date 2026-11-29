#include "apu.h"

enum { FOUR_STEP_LENGTH = 29830, FIVE_STEP_LENGTH = 37282 };

static const uint16_t noise_periods[16] = {
    4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068
};

static void set_length_enable(SdnesLengthCounter *length, bool enabled)
{
    length->enabled = enabled;
    if (!enabled) {
        length->count = 0;
        length->pending_reload = 0;
    }
}

static void latch_length_halt(SdnesLengthCounter *length, bool halt)
{
    length->pending_halt = halt;
    length->halt_pending = true;
}

static void latch_length_reload(SdnesLengthCounter *length, uint8_t data)
{
    static const uint8_t reload_lengths[32] = {
        10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
        12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30
    };
    if (length->enabled)
        length->pending_reload = reload_lengths[data >> 3];
}

static void clock_length(SdnesLengthCounter *length)
{
    if (!length->halted && length->count != 0) {
        --length->count;
        length->decremented = true;
    }
}

static void apply_length_writes(SdnesLengthCounter *length)
{
    /* The half-frame clock used the old halt and count. Its decrement
       consumes the update even when the count just reached zero. */
    if (length->pending_reload != 0 && !length->decremented)
        length->count = length->pending_reload;
    if (length->halt_pending)
        length->halted = length->pending_halt;
    length->pending_reload = 0;
    length->halt_pending = false;
    length->decremented = false;
}

static void reset_length(SdnesLengthCounter *length)
{
    set_length_enable(length, false);
    length->halt_pending = false;
    length->decremented = false;
}

static void latch_envelope_control(SdnesEnvelope *envelope, uint8_t data)
{
    envelope->period_or_volume = data & 0x0fu;
    envelope->constant_volume = (data & 0x10u) != 0;
}

static void clock_envelope(SdnesEnvelope *envelope, bool loop)
{
    if (envelope->restart_pending) {
        envelope->restart_pending = false;
        envelope->decay = 15;
        envelope->divider = envelope->period_or_volume;
    } else if (envelope->divider != 0) {
        --envelope->divider;
    } else {
        envelope->divider = envelope->period_or_volume;
        if (envelope->decay != 0)
            --envelope->decay;
        else if (loop)
            envelope->decay = 15;
    }
}

static void reset_envelope(SdnesEnvelope *envelope)
{
    envelope->divider = envelope->period_or_volume;
    envelope->decay = 0;
    envelope->restart_pending = false;
}

static uint8_t envelope_level(const SdnesEnvelope *envelope)
{
    return envelope->constant_volume ? envelope->period_or_volume : envelope->decay;
}

static uint16_t timer_high(uint16_t period, uint8_t data)
{
    return (uint16_t)((period & 0xffu) | ((data & 7u) << 8));
}

static uint16_t timer_low(uint16_t period, uint8_t data)
{
    return (uint16_t)((period & 0x0700u) | data);
}

static void write_pulse(SdnesPulse *pulse, uint16_t address, uint8_t data)
{
    switch (address & 3u) {
    case 0:
        pulse->duty = data >> 6;
        latch_length_halt(&pulse->length, (data & 0x20u) != 0);
        latch_envelope_control(&pulse->envelope, data);
        break;
    case 1:
        pulse->sweep_enabled = (data & 0x80u) != 0;
        pulse->sweep_period = (data >> 4) & 7u;
        pulse->sweep_negate = (data & 8u) != 0;
        pulse->sweep_shift = data & 7u;
        pulse->sweep_reload_pending = true;
        break;
    case 2:
        pulse->period = timer_low(pulse->period, data);
        break;
    case 3:
        pulse->period = timer_high(pulse->period, data);
        latch_length_reload(&pulse->length, data);
        pulse->duty_position = 0;
        pulse->envelope.restart_pending = true;
        break;
    }
}

static uint16_t sweep_target(const SdnesPulse *pulse, bool pulse_one)
{
    int change = pulse->period >> pulse->sweep_shift;
    if (!pulse->sweep_negate)
        return (uint16_t)(pulse->period + change);

    /* Pulse 1 uses one's complement. Pulse 2 uses two's complement. */
    int target = pulse->period - change - (pulse_one ? 1 : 0);
    return target < 0 ? 0 : (uint16_t)target;
}

static bool sweep_mutes(const SdnesPulse *pulse, uint16_t target)
{
    return pulse->period < 8 || target > 0x07ff;
}

static void clock_pulse_half_frame(SdnesPulse *pulse, bool pulse_one)
{
    clock_length(&pulse->length);
    uint16_t target = sweep_target(pulse, pulse_one);
    if (pulse->sweep_divider == 0 && pulse->sweep_enabled &&
        pulse->sweep_shift != 0 && !sweep_mutes(pulse, target))
        pulse->period = target;

    if (pulse->sweep_divider == 0 || pulse->sweep_reload_pending) {
        pulse->sweep_divider = pulse->sweep_period;
        pulse->sweep_reload_pending = false;
    } else {
        --pulse->sweep_divider;
    }
}

static void clock_pulse_timer(SdnesPulse *pulse)
{
    if (pulse->timer == 0) {
        pulse->timer = pulse->period;
        pulse->duty_position = (uint8_t)((pulse->duty_position - 1u) & 7u);
    } else {
        --pulse->timer;
    }
}

static uint8_t pulse_level(const SdnesPulse *pulse, bool pulse_one)
{
    static const uint8_t duty_pattern[4] = {0x80, 0xc0, 0xf0, 0x3f};
    bool duty_high = (duty_pattern[pulse->duty] & (1u << pulse->duty_position)) != 0;
    bool sounding = duty_high && pulse->length.count != 0 &&
                    !sweep_mutes(pulse, sweep_target(pulse, pulse_one));
    return sounding ? envelope_level(&pulse->envelope) : 0;
}

static void reset_pulse(SdnesPulse *pulse)
{
    reset_length(&pulse->length);
    reset_envelope(&pulse->envelope);
    pulse->duty_position = 0;
    pulse->timer = pulse->period;
    pulse->sweep_divider = pulse->sweep_period;
    pulse->sweep_reload_pending = false;
}

static void clock_triangle_linear(SdnesTriangle *triangle)
{
    if (triangle->linear_reload_pending)
        triangle->linear_count = triangle->linear_reload;
    else if (triangle->linear_count != 0)
        --triangle->linear_count;
    if (!triangle->length.halted)
        triangle->linear_reload_pending = false;
}

static void clock_triangle_timer(SdnesTriangle *triangle)
{
    if (triangle->timer != 0) {
        --triangle->timer;
        return;
    }
    triangle->timer = triangle->period;
    /* A closed length or linear gate holds the sequencer and its DAC value. */
    if (triangle->length.count != 0 && triangle->linear_count != 0)
        triangle->sequence_position = (uint8_t)((triangle->sequence_position + 1u) & 31u);
}

static void clock_noise_timer(SdnesNoise *noise)
{
    if (noise->timer != 0) {
        --noise->timer;
        return;
    }
    /* The periods are in CPU cycles. The divider clocks on GET only. */
    noise->timer = (uint16_t)(noise_periods[noise->period_index] / 2u - 1u);
    unsigned int tap = noise->short_mode ? 6u : 1u;
    unsigned int feedback = (noise->shift_register ^ (noise->shift_register >> tap)) & 1u;
    noise->shift_register = (uint16_t)((noise->shift_register >> 1) | (feedback << 14));
}

SdnesAudioLevels sdnes_apu_levels(const SdnesApu *apu)
{
    uint8_t position = apu->triangle.sequence_position;
    return (SdnesAudioLevels){
        .pulse1 = pulse_level(&apu->pulse[0], true),
        .pulse2 = pulse_level(&apu->pulse[1], false),
        .triangle = (uint8_t)(position < 16 ? 15 - position : position - 16),
        .noise = (apu->noise.shift_register & 1u) == 0 && apu->noise.length.count != 0 ?
            envelope_level(&apu->noise.envelope) : 0,
        .dmc = apu->dmc.level
    };
}

static void clear_frame_interrupt(SdnesApu *apu)
{
    apu->frame_interrupt_status = false;
    apu->frame_interrupt_requested = false;
    apu->clear_frame_status_at_get = false;
}

uint8_t sdnes_apu_read_status(SdnesApu *apu, uint8_t retained_internal_data)
{
    uint8_t status = retained_internal_data & 0x20u;
    if (apu->frame_interrupt_status) {
        status |= 0x40u;
        apu->clear_frame_status_at_get = true;
    }
    /* The CPU request clears now. The readable flag persists until GET. */
    apu->frame_interrupt_requested = false;
    if (apu->pulse[0].length.count != 0)
        status |= 0x01u;
    if (apu->pulse[1].length.count != 0)
        status |= 0x02u;
    if (apu->triangle.length.count != 0)
        status |= 0x04u;
    if (apu->noise.length.count != 0)
        status |= 0x08u;
    if (apu->dmc.bytes_remaining != 0)
        status |= 0x10u;
    if (apu->dmc.interrupt_requested)
        status |= 0x80u;
    return status;
}

void sdnes_apu_write(SdnesApu *apu, uint16_t address, uint8_t data, bool write_on_get)
{
    if (address >= 0x4000 && address <= 0x4007) {
        write_pulse(&apu->pulse[(address >> 2) & 1u], address, data);
        return;
    }
    switch (address) {
    case 0x4008:
        latch_length_halt(&apu->triangle.length, (data & 0x80u) != 0);
        apu->triangle.linear_reload = data & 0x7fu;
        break;
    case 0x400a:
        apu->triangle.period = timer_low(apu->triangle.period, data);
        break;
    case 0x400b:
        apu->triangle.period = timer_high(apu->triangle.period, data);
        latch_length_reload(&apu->triangle.length, data);
        apu->triangle.linear_reload_pending = true;
        break;
    case 0x400c:
        latch_envelope_control(&apu->noise.envelope, data);
        latch_length_halt(&apu->noise.length, (data & 0x20u) != 0);
        break;
    case 0x400e:
        apu->noise.period_index = data & 0x0fu;
        apu->noise.short_mode = (data & 0x80u) != 0;
        break;
    case 0x400f:
        latch_length_reload(&apu->noise.length, data);
        apu->noise.envelope.restart_pending = true;
        break;
    case 0x4010: case 0x4011: case 0x4012: case 0x4013:
        sdnes_dmc_write(&apu->dmc, address, data);
        break;
    case 0x4015:
        set_length_enable(&apu->pulse[0].length, (data & 0x01u) != 0);
        set_length_enable(&apu->pulse[1].length, (data & 0x02u) != 0);
        set_length_enable(&apu->triangle.length, (data & 0x04u) != 0);
        set_length_enable(&apu->noise.length, (data & 0x08u) != 0);
        sdnes_dmc_enable(&apu->dmc, (data & 0x10u) != 0, write_on_get);
        break;
    case 0x4017:
        apu->frame_control = data;
        if ((data & 0x40u) != 0)
            clear_frame_interrupt(apu);
        /* The new mode always starts on the second GET after the write. */
        apu->frame_restart_delay = write_on_get ? 4u : 3u;
        break;
    }
}

static void clock_frame_units(SdnesApu *apu, bool half_frame)
{
    /* Nearby frame clocks share a single output pulse window. */
    if (apu->frame_clock_inhibit != 0)
        return;
    clock_envelope(&apu->pulse[0].envelope, apu->pulse[0].length.halted);
    clock_envelope(&apu->pulse[1].envelope, apu->pulse[1].length.halted);
    clock_triangle_linear(&apu->triangle);
    clock_envelope(&apu->noise.envelope, apu->noise.length.halted);
    if (half_frame) {
        clock_pulse_half_frame(&apu->pulse[0], true);
        clock_pulse_half_frame(&apu->pulse[1], false);
        clock_length(&apu->triangle.length);
        clock_length(&apu->noise.length);
    }
    apu->frame_clock_inhibit = 2;
}

static void restart_frame_sequence(SdnesApu *apu)
{
    apu->frame_age = 0;
    apu->five_step_mode = (apu->frame_control & 0x80u) != 0;
    if (apu->five_step_mode)
        clock_frame_units(apu, true);
}

static void advance_frame_sequence(SdnesApu *apu)
{
    ++apu->frame_age;
    if (!apu->five_step_mode && apu->frame_age >= 29828) {
        bool irq_inhibited = (apu->frame_control & 0x40u) != 0;
        if (irq_inhibited && apu->frame_age == FOUR_STEP_LENGTH) {
            clear_frame_interrupt(apu);
        } else {
            apu->frame_interrupt_status = true;
            apu->frame_interrupt_requested = !irq_inhibited;
            apu->clear_frame_status_at_get = false;
        }
    }

    uint16_t last_half_frame = apu->five_step_mode ? 37281 : 29829;
    bool half_frame = apu->frame_age == 14913 || apu->frame_age == last_half_frame;
    if (half_frame || apu->frame_age == 7457 || apu->frame_age == 22371)
        clock_frame_units(apu, half_frame);

    if (apu->frame_age == (apu->five_step_mode ? FIVE_STEP_LENGTH : FOUR_STEP_LENGTH))
        apu->frame_age = 0;
    if (apu->frame_restart_delay > 0 && --apu->frame_restart_delay == 0)
        restart_frame_sequence(apu);
    if (apu->frame_clock_inhibit > 0)
        --apu->frame_clock_inhibit;
}

void sdnes_apu_clock(SdnesApu *apu, bool entering_get)
{
    if (entering_get && apu->clear_frame_status_at_get)
        clear_frame_interrupt(apu);

    if (apu->waiting_for_initial_get) {
        if (entering_get) {
            apu->waiting_for_initial_get = false;
            restart_frame_sequence(apu);
        }
    } else {
        advance_frame_sequence(apu);
    }

    apply_length_writes(&apu->pulse[0].length);
    apply_length_writes(&apu->pulse[1].length);
    apply_length_writes(&apu->triangle.length);
    apply_length_writes(&apu->noise.length);
    clock_triangle_timer(&apu->triangle);
    sdnes_dmc_clock(&apu->dmc);
    if (entering_get) {
        clock_pulse_timer(&apu->pulse[0]);
        clock_pulse_timer(&apu->pulse[1]);
        clock_noise_timer(&apu->noise);
    }
}

void sdnes_apu_power(SdnesApu *apu)
{
    *apu = (SdnesApu){.noise = {.shift_register = 1, .timer = 1}};
    sdnes_dmc_power(&apu->dmc);
}

void sdnes_apu_assert_reset(SdnesApu *apu)
{
    clear_frame_interrupt(apu);
    apu->frame_restart_delay = 0;
    apu->frame_clock_inhibit = 0;
    apu->frame_age = 0;
    apu->waiting_for_initial_get = true;
    reset_pulse(&apu->pulse[0]);
    reset_pulse(&apu->pulse[1]);
    reset_length(&apu->triangle.length);
    apu->triangle.linear_count = 0;
    apu->triangle.linear_reload_pending = false;
    apu->triangle.sequence_position = 0;
    apu->triangle.timer = apu->triangle.period;
    reset_length(&apu->noise.length);
    reset_envelope(&apu->noise.envelope);
    apu->noise.period_index = 0;
    apu->noise.timer = 1;
    sdnes_dmc_reset(&apu->dmc);
}

void sdnes_apu_release_reset(SdnesApu *apu, bool first_cycle_get)
{
    apu->waiting_for_initial_get = !first_cycle_get;
    if (first_cycle_get)
        restart_frame_sequence(apu);
}
