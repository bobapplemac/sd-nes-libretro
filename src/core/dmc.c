#include "dmc.h"

static const uint16_t cpu_cycle_periods[16] = {
    428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54
};

void sdnes_dmc_power(SdnesDmc *dmc)
{
    *dmc = (SdnesDmc){
        .sample_start = 0xc000,
        .sample_length = 1,
        .timer = cpu_cycle_periods[0],
        .silent = true,
        .bits_remaining = 8
    };
}

void sdnes_dmc_reset(SdnesDmc *dmc)
{
    dmc->level &= 1u;
    dmc->interrupt_requested = false;
    dmc->bytes_remaining = 0;
    dmc->reader_address = 0;
    dmc->timer = cpu_cycle_periods[dmc->rate_index];
    dmc->buffer_full = false;
    dmc->shift_register = 0;
    dmc->silent = true;
    dmc->bits_remaining = 8;
    dmc->direct_level_pending = false;
    dmc->load_delay = 0;
    dmc->stop_delay = 0;
    dmc->halt_request = DMC_HALT_NONE;
    dmc->stop_reader_at_boundary = false;
    dmc->terminal_fetch_in_abort_window = false;
}

void sdnes_dmc_write(SdnesDmc *dmc, uint16_t address, uint8_t data)
{
    switch (address) {
    case 0x4010:
        dmc->interrupt_enabled = (data & 0x80u) != 0;
        dmc->loop = (data & 0x40u) != 0;
        dmc->rate_index = data & 0x0fu;
        if (!dmc->interrupt_enabled)
            dmc->interrupt_requested = false;
        break;
    case 0x4011:
        dmc->direct_level = data & 0x7fu;
        dmc->direct_level_pending = true;
        break;
    case 0x4012:
        dmc->sample_start = (uint16_t)(0xc000u | ((unsigned int)data << 6));
        break;
    case 0x4013:
        dmc->sample_length = (uint16_t)(((unsigned int)data << 4) | 1u);
        break;
    }
}

static void restart_reader(SdnesDmc *dmc)
{
    dmc->reader_address = dmc->sample_start;
    dmc->bytes_remaining = dmc->sample_length;
}

void sdnes_dmc_enable(SdnesDmc *dmc, bool enabled, bool write_on_get)
{
    dmc->interrupt_requested = false;
    if (!enabled) {
        if (dmc->stop_delay == 0)
            dmc->stop_delay = write_on_get ? 3u : 2u;
    } else if (dmc->bytes_remaining == 0) {
        restart_reader(dmc);
        /* A new load first halts on the second GET after the write. */
        dmc->load_delay = write_on_get ? 4u : 3u;
    }
}

static void clock_output_bit(SdnesDmc *dmc)
{
    if (!dmc->silent) {
        if ((dmc->shift_register & 1u) != 0) {
            if (dmc->level <= 125)
                dmc->level += 2;
        } else if (dmc->level >= 2) {
            dmc->level -= 2;
        }
        dmc->shift_register >>= 1;
    }

    if (--dmc->bits_remaining != 0)
        return;
    dmc->bits_remaining = 8;
    dmc->silent = !dmc->buffer_full;
    if (dmc->buffer_full) {
        dmc->shift_register = dmc->sample_buffer;
        dmc->buffer_full = false;
        if (dmc->terminal_fetch_in_abort_window)
            dmc->halt_request = DMC_HALT_ABORTED_RELOAD;
        else if (dmc->bytes_remaining != 0 && dmc->load_delay == 0 &&
                 dmc->halt_request == DMC_HALT_NONE)
            dmc->halt_request = DMC_HALT_RELOAD;
    }
    dmc->terminal_fetch_in_abort_window = false;
}

void sdnes_dmc_clock(SdnesDmc *dmc)
{
    dmc->halt_request = DMC_HALT_NONE;
    dmc->stop_reader_at_boundary = false;
    if (dmc->load_delay > 0 && --dmc->load_delay == 0 &&
        !dmc->buffer_full && dmc->bytes_remaining != 0)
        dmc->halt_request = DMC_HALT_LOAD;

    /* Expiry clocks the bit. The following boundary latches the rate after
       a simultaneous $4010 write has closed. */
    if (dmc->timer == 0)
        dmc->timer = cpu_cycle_periods[dmc->rate_index];
    if (--dmc->timer == 0)
        clock_output_bit(dmc);

    /* A concurrent timer clock still shifts. The direct load wins at the DAC. */
    if (dmc->direct_level_pending) {
        dmc->level = dmc->direct_level;
        dmc->direct_level_pending = false;
    }

    if (dmc->stop_delay > 0 && --dmc->stop_delay == 0) {
        dmc->stop_reader_at_boundary = true;
        if (dmc->halt_request == DMC_HALT_RELOAD)
            dmc->halt_request = DMC_HALT_ABORTED_RELOAD;
        dmc->bytes_remaining = 0;
        dmc->load_delay = 0;
    }
}

void sdnes_dmc_fetch(SdnesDmc *dmc, uint8_t data)
{
    if (dmc->bytes_remaining == 0)
        return;
    dmc->sample_buffer = data;
    dmc->buffer_full = true;
    dmc->reader_address = dmc->reader_address == 0xffff ?
        0x8000 : (uint16_t)(dmc->reader_address + 1u);
    if (--dmc->bytes_remaining != 0)
        return;

    if (dmc->loop) {
        restart_reader(dmc);
        return;
    }
    dmc->interrupt_requested = dmc->interrupt_enabled;
    /* The early RP2A03G only halts a read for this terminal fetch window. */
    dmc->terminal_fetch_in_abort_window =
        dmc->sample_length == 1 && dmc->bits_remaining == 1 && dmc->timer == 2;
}
