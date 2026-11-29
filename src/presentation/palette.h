#ifndef SDNES_PRESENTATION_PALETTE_H
#define SDNES_PRESENTATION_PALETTE_H

#include <stdint.h>

enum { SDNES_PALETTE_CODES = 64, SDNES_EMPHASIS_BANKS = 8 };

/* Host display approximation used by the canonical frame qualification. */
void sdnes_palette_init(uint32_t colors[SDNES_PALETTE_CODES * SDNES_EMPHASIS_BANKS]);

#endif
