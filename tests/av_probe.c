#include "audio.h"
#include "board.h"
#include "nrom_fixture.h"
#include "palette.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FRAME_WIDTH = 256, FRAME_HEIGHT = 240 };

static void little_endian(uint8_t *bytes, uint64_t value, size_t width)
{
    for (size_t index = 0; index < width; ++index) {
        bytes[index] = (uint8_t)value;
        value >>= 8;
    }
}

static bool write_video(FILE *video, const SdnesBoard *board, uint64_t frame, bool pixel)
{
    uint8_t record[32] = {0};
    little_endian(record, frame, 8);
    little_endian(record + 8, board->master_transition, 8);
    if (pixel) {
        record[16] = 1; /* VideoEventKind.Pixel */
        little_endian(record + 20, board->ppu.scanline, 4);
        little_endian(record + 24, board->ppu.dot, 4);
        record[28] = board->ppu.pixel.x;
        record[29] = board->ppu.pixel.y;
        record[30] = board->ppu.pixel.color;
        record[31] = board->ppu.pixel.emphasis;
    }
    return fwrite(record, 1, sizeof record, video) == sizeof record;
}

static bool at_frame_start(const SdnesBoard *board)
{
    return board->reset.released && board->ppu.dot_boundary && board->ppu.scanline == 0 && board->ppu.dot == 0;
}

static bool advance(SdnesBoard *board, unsigned int step)
{
    if (sdnes_board_advance(board, step))
        return true;
    fprintf(stderr, "Fault %d at transition %" PRIu64 ", address $%04x.\n",
            (int)board->fault.kind, board->master_transition, (unsigned int)board->fault.address);
    return false;
}

static bool replay_av(SdnesBoard *board, FILE *video, FILE *audio, unsigned int batches)
{
    enum { PRESS_EDGE = 123, RESET_EDGE = 2601233, BATCH_SIZE = 12001 };
    SdnesAudio resampler;
    SdnesAudioLevels levels = sdnes_apu_levels(&board->cpu.apu);
    sdnes_audio_power(&resampler, levels);
    uint64_t frame = 0;
    for (unsigned int batch = 1; batch <= batches; ++batch) {
        uint64_t end = batch * BATCH_SIZE;
        while (board->master_transition < end) {
            uint64_t edge = board->master_transition;
            unsigned int step = sdnes_board_next_action(board);
            uint64_t limit = end;
            if (edge < PRESS_EDGE && PRESS_EDGE < limit)
                limit = PRESS_EDGE;
            else if (edge >= PRESS_EDGE && edge < RESET_EDGE && RESET_EDGE < limit)
                limit = RESET_EDGE;
            if (step > limit - edge)
                step = (unsigned int)(limit - edge);
            if (edge + step == PRESS_EDGE)
                board->controllers[0].buttons = 0x81;
            if (edge + step == RESET_EDGE)
                sdnes_reset_request(&board->reset);

            if (!advance(board, step))
                return false;
            if (at_frame_start(board) && !write_video(video, board, ++frame, false))
                return false;
            if (board->reset.released && board->ppu.dot_boundary && board->ppu.pixel_valid &&
                !write_video(video, board, frame, true))
                return false;
            if (board->cpu.cycle_boundary)
                levels = sdnes_apu_levels(&board->cpu.apu);
            int16_t pcm;
            if (sdnes_audio_advance(&resampler, board->master_transition, levels, &pcm)) {
                uint8_t bytes[2];
                little_endian(bytes, (uint16_t)pcm, sizeof bytes);
                if (fwrite(bytes, 1, sizeof bytes, audio) != sizeof bytes)
                    return false;
            }
        }
    }
    return true;
}

static bool replay_commercial(SdnesBoard *board, FILE *output)
{
    uint32_t palette[SDNES_PALETTE_CODES * SDNES_EMPHASIS_BANKS];
    sdnes_palette_init(palette);
    uint8_t frame_bytes[FRAME_WIDTH * FRAME_HEIGHT * 4];
    uint64_t frame = 0;
    uint64_t first_edge = 0;
    uint32_t first_color = 0;
    bool nonuniform = false;
    while (board->master_transition < 32000000u) {
        if (!advance(board, sdnes_board_next_action(board)))
            return false;
        if (at_frame_start(board)) {
            ++frame;
            first_edge = board->master_transition;
            nonuniform = false;
        }
        if (!board->ppu.pixel_valid)
            continue;
        SdnesPixel pixel = board->ppu.pixel;
        unsigned int pixel_index = pixel.y * FRAME_WIDTH + pixel.x;
        uint32_t color = palette[pixel.emphasis * SDNES_PALETTE_CODES + pixel.color];
        if (pixel_index == 0)
            first_color = color;
        else if (color != first_color)
            nonuniform = true;
        little_endian(frame_bytes + pixel_index * 4u, color, 4);
        if (nonuniform && pixel_index == FRAME_WIDTH * FRAME_HEIGHT - 1) {
            printf("%" PRIu64 " %" PRIu64 " %" PRIu64 "\n", frame, first_edge, board->master_transition);
            return fwrite(frame_bytes, 1, sizeof frame_bytes, output) == sizeof frame_bytes;
        }
    }
    fputs("No nonuniform frame within the reference budget.\n", stderr);
    return false;
}

int main(int argc, char **argv)
{
    bool av = (argc == 5 || argc == 7) && strcmp(argv[1], "av") == 0;
    bool commercial = argc == 4 && strcmp(argv[1], "commercial") == 0;
    if (!av && !commercial) {
        fputs("Usage: av_probe av <offset> <video-file> <pcm-file> [<rom-path> <batches>]\n"
              "       av_probe commercial <rom-path> <argb-file>\n", stderr);
        return EXIT_FAILURE;
    }
    unsigned int offset = 0;
    unsigned int batches = 260;
    if (av) {
        if (strlen(argv[2]) != 1 || strchr("0246", argv[2][0]) == NULL)
            return EXIT_FAILURE;
        offset = (unsigned int)(argv[2][0] - '0');
    }
    if (argc == 7) {
        char *end;
        unsigned long count = strtoul(argv[6], &end, 10);
        if (*end != '\0' || count == 0 || count > 100000)
            return EXIT_FAILURE;
        batches = (unsigned int)count;
    }

    SdnesCartridge *cartridge;
    const char *workload = av ? (argc == 7 ? argv[5] : "render") : argv[2];
    if (sdnes_fixture_load(workload, &cartridge) != SDNES_CARTRIDGE_OK)
        return EXIT_FAILURE;

    FILE *video = fopen(argv[3], "wb");
    FILE *audio = av ? fopen(argv[4], "wb") : NULL;
    SdnesBoard board;
    bool passed = video != NULL && (!av || audio != NULL) &&
        sdnes_board_power(&board, cartridge, offset, true) &&
        (av ? replay_av(&board, video, audio, batches) : replay_commercial(&board, video));
    if (video != NULL && fclose(video) != 0)
        passed = false;
    if (audio != NULL && fclose(audio) != 0)
        passed = false;
    sdnes_cartridge_free(cartridge);
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
