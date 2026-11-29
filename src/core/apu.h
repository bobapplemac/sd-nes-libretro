#ifndef SDNES_APU_H
#define SDNES_APU_H

#include "dmc.h"

typedef struct {
    uint8_t count;
    uint8_t pending_reload;
    bool enabled;
    bool halted;
    bool pending_halt;
    bool halt_pending;
    bool decremented;
} SdnesLengthCounter;

typedef struct {
    uint8_t period_or_volume;
    uint8_t divider;
    uint8_t decay;
    bool constant_volume;
    bool restart_pending;
} SdnesEnvelope;

typedef struct {
    SdnesLengthCounter length;
    SdnesEnvelope envelope;
    uint16_t period;
    uint16_t timer;
    uint8_t duty;
    uint8_t duty_position;
    bool sweep_enabled;
    bool sweep_negate;
    uint8_t sweep_shift;
    uint8_t sweep_period;
    uint8_t sweep_divider;
    bool sweep_reload_pending;
} SdnesPulse;

typedef struct {
    SdnesLengthCounter length;
    uint16_t period;
    uint16_t timer;
    uint8_t linear_reload;
    uint8_t linear_count;
    bool linear_reload_pending;
    uint8_t sequence_position;
} SdnesTriangle;

typedef struct {
    SdnesLengthCounter length;
    SdnesEnvelope envelope;
    uint16_t shift_register;
    uint16_t timer;
    uint8_t period_index;
    bool short_mode;
} SdnesNoise;

typedef struct {
    uint8_t pulse1;
    uint8_t pulse2;
    uint8_t triangle;
    uint8_t noise;
    uint8_t dmc;
} SdnesAudioLevels;

typedef struct {
    SdnesPulse pulse[2];
    SdnesTriangle triangle;
    SdnesNoise noise;
    SdnesDmc dmc;
    uint16_t frame_age;
    uint8_t frame_control;
    uint8_t frame_restart_delay;
    uint8_t frame_clock_inhibit;
    bool five_step_mode;
    bool waiting_for_initial_get;
    bool frame_interrupt_status;
    bool frame_interrupt_requested;
    bool clear_frame_status_at_get;
} SdnesApu;

void sdnes_apu_power(SdnesApu *apu);
void sdnes_apu_assert_reset(SdnesApu *apu);
void sdnes_apu_release_reset(SdnesApu *apu, bool first_cycle_get);
void sdnes_apu_write(SdnesApu *apu, uint16_t address, uint8_t data, bool write_on_get);
uint8_t sdnes_apu_read_status(SdnesApu *apu, uint8_t retained_internal_data);
void sdnes_apu_clock(SdnesApu *apu, bool entering_get);
SdnesAudioLevels sdnes_apu_levels(const SdnesApu *apu);

#endif
