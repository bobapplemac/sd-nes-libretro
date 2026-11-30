#ifndef SDNES_LIBRETRO_STATE_H
#define SDNES_LIBRETRO_STATE_H

#include "audio.h"
#include "board.h"

enum { SDNES_STATE_SIZE = 16 * 1024 };

typedef struct {
    SdnesBoard board;
    SdnesAudio audio;
    SdnesAudioLevels levels;
    bool frame_started;
} SdnesState;

uint64_t sdnes_state_fingerprint(const void *data, size_t size);
bool sdnes_state_write(const SdnesState *state, uint64_t rom, void *data, size_t size);
bool sdnes_state_read(SdnesState *state, uint64_t rom, const void *data, size_t size);

#endif
