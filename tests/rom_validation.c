#include "board.h"
#include "nrom_fixture.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool advance_towards(SdnesBoard *board, uint64_t end)
{
    unsigned int step = sdnes_board_next_action(board);
    uint64_t remaining = end - board->master_transition;
    if (step > remaining)
        step = (unsigned int)remaining;
    if (sdnes_board_advance(board, step))
        return true;
    fprintf(stderr, "Board fault %d at transition %" PRIu64 ", address $%04x, "
            "data $%02x, driven $%02x, known $%02x, conflict $%02x.\n",
            (int)board->fault.kind, board->master_transition, (unsigned int)board->fault.address,
            (unsigned int)board->fault.sample.value, (unsigned int)board->fault.sample.driven,
            (unsigned int)board->fault.sample.known, (unsigned int)board->fault.sample.conflict);
    return false;
}

static bool advance_to(SdnesBoard *board, uint64_t end)
{
    while (board->master_transition < end) {
        if (!advance_towards(board, end))
            return false;
    }
    return true;
}

static bool run_accuracy_coin(SdnesBoard *board)
{
    const uint64_t press = 28589441;
    const uint64_t release = 30059441;
    const uint64_t end = 3000059440;
    if (!advance_to(board, press - 1u))
        return false;
    board->controllers[0].buttons = 0x08;
    if (!advance_to(board, release - 1u))
        return false;
    board->controllers[0].buttons = 0;
    if (!advance_to(board, end))
        return false;

    const uint8_t *tally = board->wram.bytes + 0x35;
    if (tally[0] != 0 || tally[2] != 147 || tally[3] != 147 || tally[10] != 0) {
        fputs("AccuracyCoin tally:", stderr);
        for (unsigned int index = 0; index < 11; ++index)
            fprintf(stderr, " %02x", (unsigned int)tally[index]);
        fputc('\n', stderr);
        return false;
    }
    for (unsigned int index = 0; index < 256; ++index)
        printf("%02x", (unsigned int)board->wram.bytes[0x400u + index]);
    printf("\n");
    return true;
}

static bool run_mapperel(SdnesBoard *board)
{
    if (!advance_to(board, 80000000))
        return false;
    /* The v0.02 linker layout places the fixture's published result at $17. */
    for (unsigned int offset = 0x17; offset <= 0x20; ++offset)
        printf("%02x", (unsigned int)sdnes_ram_read(&board->wram, (uint16_t)offset));
    putchar('\n');
    return true;
}

static bool wait_for_test_status(SdnesBoard *board, uint64_t end, bool reset_request, uint8_t *status)
{
    uint8_t report[4] = {0};
    bool window_open = false;
    while (board->master_transition < end) {
        if (!advance_towards(board, end))
            return false;
        uint16_t address = board->cpu.external_address;
        SdnesBusSample data = board->cpu_data.sample;
        bool qualified = (address & 0xfffcu) == 0x6000u && !board->cpu.external_read &&
                         sdnes_rp2a03_m2_high(&board->cpu, board->reset.released) &&
                         data.driven == UINT8_MAX && data.known == UINT8_MAX && data.conflict == 0;
        bool opened = qualified && !window_open;
        window_open = qualified;
        if (!opened)
            continue;

        /* Observe the fixture protocol on the external bus without adding PRG RAM. */
        unsigned int index = address - 0x6000u;
        report[index] = data.value;
        bool valid_status = reset_request ? data.value == 0x81 : data.value < 0x80;
        if (index == 0 && report[1] == 0xde && report[2] == 0xb0 && report[3] == 0x61 &&
            valid_status) {
            *status = data.value;
            return true;
        }
    }
    fprintf(stderr, "No %s by transition %" PRIu64 ".\n",
            reset_request ? "reset request" : "final status", end);
    return false;
}

static bool check_apu_frame_age(const SdnesBoard *board)
{
    uint8_t age = sdnes_ram_read(&board->wram, 0x0226);
    if (age >= 9 && age <= 12) {
        printf("Effective $4017 write after %u CPU cycles\n", (unsigned int)age);
        return true;
    }
    fprintf(stderr, "Unexpected effective $4017 write age %u\n", (unsigned int)age);
    return false;
}

static bool run_blargg(SdnesBoard *board, uint64_t end, uint64_t reset, bool check_apu)
{
    uint8_t status;
    if (reset != 0) {
        if (!wait_for_test_status(board, reset - 1u, true, &status))
            return false;
        printf("Reset requested at transition %" PRIu64 "\n", board->master_transition);
        if (!advance_to(board, reset - 1u) || (check_apu && !check_apu_frame_age(board)))
            return false;
        sdnes_reset_request(&board->reset);
    }
    if (!wait_for_test_status(board, end, false, &status))
        return false;
    printf("Result $%02x at transition %" PRIu64 "\n", (unsigned int)status, board->master_transition);
    return status == 0 && (!check_apu || check_apu_frame_age(board));
}

static bool parse_edge(const char *text, uint64_t *edge)
{
    if (*text < '0' || *text > '9')
        return false;
    char *tail;
    errno = 0;
    uintmax_t value = strtoumax(text, &tail, 10);
    if (errno != 0 || *tail != '\0' || value > UINT64_MAX)
        return false;
    *edge = (uint64_t)value;
    return true;
}

int main(int argc, char **argv)
{
    bool accuracy = argc == 3 && strcmp(argv[1], "accuracy-coin") == 0;
    bool mapperel = argc == 3 && strcmp(argv[1], "mapperel") == 0;
    uint64_t end = 0;
    uint64_t reset = 0;
    bool blargg = (argc == 5 || argc == 6) && strcmp(argv[1], "blargg") == 0 &&
                  parse_edge(argv[3], &end) && parse_edge(argv[4], &reset) && reset < end &&
                  (argc == 5 || strcmp(argv[5], "check-apu-age") == 0);
    if (!accuracy && !blargg && !mapperel) {
        fputs("Usage: rom_validation accuracy-coin <rom>\n"
              "       rom_validation mapperel <rom>\n"
              "       rom_validation blargg <rom> <end-edge> <reset-edge> [check-apu-age]\n", stderr);
        return EXIT_FAILURE;
    }

    SdnesCartridge *cartridge;
    if (sdnes_fixture_load(argv[2], &cartridge) != SDNES_CARTRIDGE_OK) {
        fprintf(stderr, "Could not load fixture: %s\n", argv[2]);
        return EXIT_FAILURE;
    }
    SdnesBoard board;
    bool passed = sdnes_board_power(&board, cartridge, 0, true);
    if (passed) {
        if (accuracy)
            passed = run_accuracy_coin(&board);
        else if (mapperel)
            passed = run_mapperel(&board);
        else
            passed = run_blargg(&board, end, reset, argc == 6);
    }
    sdnes_cartridge_free(cartridge);
    return passed && fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
