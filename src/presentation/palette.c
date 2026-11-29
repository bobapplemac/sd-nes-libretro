#include "palette.h"

#include <math.h>

static uint32_t display_byte(double intensity)
{
    if (intensity <= 0)
        return 0;
    if (intensity >= 1)
        return 255;
    return (uint32_t)round(intensity * 255);
}

static uint32_t color_for(unsigned int code, unsigned int emphasis)
{
    static const double lightness_by_level[] = {0.27, 0.46, 0.68, 0.83};
    static const double saturation_by_level[] = {0.80, 0.82, 0.80, 0.66};
    static const uint8_t neutral_by_level[] = {0x64, 0xad, 0xf8, 0xff};
    static const uint8_t dark_neutral_by_level[] = {0, 0, 0x46, 0xa8};
    const double attenuation = 0.82;

    unsigned int level = code >> 4;
    unsigned int hue = code & 15u;
    double red = 0;
    double green = 0;
    double blue = 0;
    if (hue == 0 || hue >= 13) {
        uint8_t neutral = 0;
        if (hue == 0)
            neutral = neutral_by_level[level];
        else if (hue == 13)
            neutral = dark_neutral_by_level[level];
        red = green = blue = neutral / 255.0;
    } else {
        /* Twelve hues with code 1 near blue and code 6 near red. */
        double sector = ((222u + (hue - 1u) * 30u) % 360u) / 60.0;
        double lightness = lightness_by_level[level];
        double chroma = (1 - fabs(2 * lightness - 1)) * saturation_by_level[level];
        double intermediate = chroma * (1 - fabs(fmod(sector, 2) - 1));
        switch ((unsigned int)sector) {
        case 0: red = chroma; green = intermediate; break;
        case 1: red = intermediate; green = chroma; break;
        case 2: green = chroma; blue = intermediate; break;
        case 3: green = intermediate; blue = chroma; break;
        case 4: red = intermediate; blue = chroma; break;
        default: red = chroma; blue = intermediate; break;
        }
        double offset = lightness - chroma / 2;
        red += offset;
        green += offset;
        blue += offset;
    }
    if ((emphasis & 1u) != 0) {
        green *= attenuation;
        blue *= attenuation;
    }
    if ((emphasis & 2u) != 0) {
        red *= attenuation;
        blue *= attenuation;
    }
    if ((emphasis & 4u) != 0) {
        red *= attenuation;
        green *= attenuation;
    }
    return UINT32_C(0xff000000) | (display_byte(red) << 16) |
           (display_byte(green) << 8) | display_byte(blue);
}

void sdnes_palette_init(uint32_t colors[SDNES_PALETTE_CODES * SDNES_EMPHASIS_BANKS])
{
    for (unsigned int emphasis = 0; emphasis < SDNES_EMPHASIS_BANKS; ++emphasis) {
        for (unsigned int code = 0; code < SDNES_PALETTE_CODES; ++code)
            colors[emphasis * SDNES_PALETTE_CODES + code] = color_for(code, emphasis);
    }
}
