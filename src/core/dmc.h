#ifndef SDNES_DMC_H
#define SDNES_DMC_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DMC_HALT_NONE,
    DMC_HALT_LOAD,
    DMC_HALT_RELOAD,
    DMC_HALT_ABORTED_RELOAD
} SdnesDmcHalt;

typedef struct {
    uint16_t sample_start;
    uint16_t sample_length;
    uint16_t reader_address;
    uint16_t bytes_remaining;
    bool interrupt_enabled;
    bool interrupt_requested;
    bool loop;
    uint8_t rate_index;
    uint16_t timer;

    uint8_t sample_buffer;
    bool buffer_full;
    uint8_t shift_register;
    bool silent;
    uint8_t bits_remaining;
    uint8_t level;
    uint8_t direct_level;
    bool direct_level_pending;

    uint8_t load_delay;
    uint8_t stop_delay;
    SdnesDmcHalt halt_request;
    bool stop_reader_at_boundary;
    bool terminal_fetch_in_abort_window;
} SdnesDmc;

void sdnes_dmc_power(SdnesDmc *dmc);
void sdnes_dmc_reset(SdnesDmc *dmc);
void sdnes_dmc_write(SdnesDmc *dmc, uint16_t address, uint8_t data);
void sdnes_dmc_enable(SdnesDmc *dmc, bool enabled, bool write_on_get);
void sdnes_dmc_clock(SdnesDmc *dmc);
void sdnes_dmc_fetch(SdnesDmc *dmc, uint8_t data);

#endif
