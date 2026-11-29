#ifndef SDNES_PRESENTATION_AUDIO_H
#define SDNES_PRESENTATION_AUDIO_H

#include "apu.h"

enum {
    SDNES_SAMPLE_RATE = 48000,
    SDNES_MASTER_TRANSITIONS_NUMERATOR = 472500000,
    SDNES_MASTER_TRANSITIONS_DENOMINATOR = 11
};

typedef struct {
    SdnesAudioLevels levels;
    float retained_mix;
    float staged_mix;
    bool staged;
    uint64_t sample_floor;
    uint32_t grid_remainder;
    float previous_input;
    float previous_output;
} SdnesAudio;

void sdnes_audio_power(SdnesAudio *audio, SdnesAudioLevels levels);
/* Call at the ordered motherboard settlements, at most 24 transitions
   apart. At most one 48 kHz mono PCM sample becomes due per call. */
bool sdnes_audio_advance(SdnesAudio *audio, uint64_t edge, SdnesAudioLevels levels, int16_t *pcm);

#endif
