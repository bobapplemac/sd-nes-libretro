#ifndef SDNES_BOARD_H
#define SDNES_BOARD_H

#include "cartridge.h"
#include "controller.h"
#include "mmc1.h"
#include "mmc3.h"
#include "ppu.h"
#include "ram.h"
#include "reset.h"
#include "rp2a03.h"

typedef enum {
    SDNES_CPU_MEMORY_IDLE,
    SDNES_CPU_MEMORY_WRAM,
    SDNES_CPU_MEMORY_PPU,
    SDNES_CPU_MEMORY_PRG
} SdnesCpuMemorySelection;

typedef enum {
    SDNES_FAULT_NONE,
    SDNES_FAULT_CPU_READ,
    SDNES_FAULT_PPU_REGISTER_WRITE,
    SDNES_FAULT_PPU_REFILL,
    SDNES_FAULT_PPU_MEMORY_READ,
    SDNES_FAULT_PPU_ADDRESS,
    SDNES_FAULT_WRAM_WRITE,
    SDNES_FAULT_CIRAM_WRITE,
    SDNES_FAULT_CARTRIDGE_WRITE,
    SDNES_FAULT_CARTRIDGE_CHR_WRITE
} SdnesBoardFaultKind;

typedef struct {
    SdnesBoardFaultKind kind;
    uint16_t address;
    SdnesBusSample sample;
} SdnesBoardFault;

typedef struct {
    uint64_t master_transition;
    SdnesReset reset;
    SdnesRp2a03 cpu;
    SdnesPpu ppu;
    SdnesBus cpu_data;
    SdnesBus ppu_ad;
    SdnesRam wram;
    SdnesRam ciram;
    SdnesController controllers[2];
    bool controller_connected[2];
    const SdnesCartridge *cartridge;
    SdnesCartridgeBoard cartridge_board;
    bool has_mmc3;
    union {
        SdnesMmc1 mmc1;
        SdnesMmc3 mmc3;
    } mapper;

    SdnesCpuMemorySelection cpu_selection;
    uint16_t ppu_address;
    bool ppu_read_was_active;
    uint64_t ppu_overlap_capture_transition;
    SdnesBoardFault fault;
} SdnesBoard;

/* The caller retains and owns the cartridge throughout board use. */
bool sdnes_board_power(SdnesBoard *board, const SdnesCartridge *cartridge,
                       unsigned int startup_offset, bool starts_on_get);
/* The returned RAM belongs to the powered board and survives warm reset. */
uint8_t *sdnes_board_save_ram(SdnesBoard *board, size_t *size);
unsigned int sdnes_board_next_action(const SdnesBoard *board);
/* Steps at most to the next action. Returns false on invalid steps or a fault. */
bool sdnes_board_advance(SdnesBoard *board, unsigned int transitions);

#endif
