#ifndef SDNES_RP2A03_H
#define SDNES_RP2A03_H

#include "apu.h"
#include "bus.h"
#include "cpu.h"

enum { RP2A03_TRANSITIONS_PER_CYCLE = 24 };

typedef enum {
    RP2A03_CORE,
    RP2A03_HELD_CORE_READ,
    RP2A03_OAM_READ,
    RP2A03_OAM_WRITE,
    RP2A03_DMC_READ
} SdnesCpuBusOwner;

typedef enum {
    RP2A03_NO_TRANSFER,
    RP2A03_EXTERNAL_TRANSFER,
    RP2A03_UNDEFINED_READ
} SdnesCpuTransfer;

typedef struct {
    SdnesCpu cpu;
    SdnesApu apu;
    SdnesCpuBusOwner bus_owner;
    uint16_t external_address;
    bool external_read;
    unsigned int cycle_phase;
    bool cycle_boundary;
    bool get_cycle;
    bool reset_starts_on_get;
    uint8_t internal_data;
    uint8_t controller_outputs;
    uint8_t controller_read_port;
    uint8_t pending_controller_outputs;
    bool controller_outputs_pending;

    uint8_t oam_source_page;
    uint16_t oam_source_offset;
    uint8_t oam_buffer;
    bool oam_buffer_full;
    bool oam_halt_pending;
    bool oam_active;
    SdnesDmcHalt dmc_halt_pending;
    bool dmc_halt_delayed_by_write;
    bool dmc_dummy_read_pending;
    bool dmc_sample_get_pending;
} SdnesRp2a03;

void sdnes_rp2a03_power(SdnesRp2a03 *chip, bool reset_starts_on_get);
void sdnes_rp2a03_apply_reset(SdnesRp2a03 *chip, bool released);
unsigned int sdnes_rp2a03_next_strobe(const SdnesRp2a03 *chip);
bool sdnes_rp2a03_m2_high(const SdnesRp2a03 *chip, bool reset_released);
bool sdnes_rp2a03_controller_overlap(const SdnesRp2a03 *chip);
SdnesCpuTransfer sdnes_rp2a03_clock(SdnesRp2a03 *chip, unsigned int phase,
                                   bool reset_released, bool nmi_n, bool cartridge_irq_n,
                                   SdnesBusSample previous_data, bool wram_driving_oam);
int sdnes_rp2a03_publish_cycle(SdnesRp2a03 *chip, bool reset_released);
bool sdnes_rp2a03_publish_strobe(SdnesRp2a03 *chip, bool reset_released, int *data_drive);

#endif
