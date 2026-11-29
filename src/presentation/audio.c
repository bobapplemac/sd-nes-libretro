#include "audio.h"

enum { GRID_DENOMINATOR = SDNES_SAMPLE_RATE * SDNES_MASTER_TRANSITIONS_DENOMINATOR };

static float mix(SdnesAudioLevels levels)
{
    int pulse_sum = levels.pulse1 + levels.pulse2;
    double pulse = pulse_sum == 0 ? 0 : 95.88 / (8128.0 / pulse_sum + 100);
    double other_inputs = levels.triangle / 8227.0 + levels.noise / 12241.0 + levels.dmc / 22638.0;
    double other = other_inputs == 0 ? 0 : 159.79 / (1 / other_inputs + 100);
    return (float)(pulse + other);
}

static bool same_levels(SdnesAudioLevels first, SdnesAudioLevels second)
{
    return first.pulse1 == second.pulse1 && first.pulse2 == second.pulse2 &&
           first.triangle == second.triangle && first.noise == second.noise && first.dmc == second.dmc;
}

static int16_t filter_and_quantize(SdnesAudio *audio, float input)
{
    audio->previous_output = input - audio->previous_input + 0.995f * audio->previous_output;
    audio->previous_input = input;
    float output = audio->previous_output * 0.35f;
    if (output > 1.0f)
        output = 1.0f;
    else if (output < -1.0f)
        output = -1.0f;

    float scaled = output * 32767.0f;
    int32_t whole = (int32_t)scaled;
    float fraction = scaled - (float)whole;
    /* Match the reference's nearest, ties-to-even conversion. */
    if (fraction > 0.5f || (fraction == 0.5f && whole % 2 != 0))
        ++whole;
    else if (fraction < -0.5f || (fraction == -0.5f && whole % 2 != 0))
        --whole;
    return (int16_t)whole;
}

static void advance_grid(SdnesAudio *audio)
{
    uint32_t next = audio->grid_remainder + SDNES_MASTER_TRANSITIONS_NUMERATOR;
    audio->sample_floor += next / GRID_DENOMINATOR;
    audio->grid_remainder = next % GRID_DENOMINATOR;
    audio->staged = false;
}

void sdnes_audio_power(SdnesAudio *audio, SdnesAudioLevels levels)
{
    *audio = (SdnesAudio){.levels = levels, .retained_mix = mix(levels)};
}

bool sdnes_audio_advance(SdnesAudio *audio, uint64_t edge, SdnesAudioLevels levels, int16_t *pcm)
{
    bool produced = audio->sample_floor < edge;
    if (produced) {
        float input = audio->staged ? audio->staged_mix : audio->retained_mix;
        *pcm = filter_and_quantize(audio, input);
        advance_grid(audio);
    }

    if (!same_levels(audio->levels, levels)) {
        audio->levels = levels;
        audio->retained_mix = mix(levels);
    }
    if (audio->sample_floor == edge) {
        /* Take the DAC state at floor(sample time), and deliver on the first
           edge through which a complete sample interval has advanced. */
        if (audio->grid_remainder == 0) {
            *pcm = filter_and_quantize(audio, audio->retained_mix);
            advance_grid(audio);
            produced = true;
        } else {
            audio->staged_mix = audio->retained_mix;
            audio->staged = true;
        }
    }
    return produced;
}
