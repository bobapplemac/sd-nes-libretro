#ifndef SDNES_NROM_FIXTURE_H
#define SDNES_NROM_FIXTURE_H

#include "cartridge.h"

/* The three authored Turbo workloads also accept an explicit local ROM path. */
SdnesCartridgeResult sdnes_fixture_load(const char *workload, SdnesCartridge **cartridge);

#endif
