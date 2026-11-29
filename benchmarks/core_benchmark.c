#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "board.h"
#include "nrom_fixture.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>

static double wall_seconds(void)
{
    LARGE_INTEGER frequency, current;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&current))
        exit(EXIT_FAILURE);
    return (double)current.QuadPart / (double)frequency.QuadPart;
}

static double file_seconds(FILETIME time)
{
    uint64_t ticks = ((uint64_t)time.dwHighDateTime << 32) | time.dwLowDateTime;
    return (double)ticks / 10000000.0;
}

static double cpu_seconds(void)
{
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
        exit(EXIT_FAILURE);
    return file_seconds(kernel) + file_seconds(user);
}
#else
#include <time.h>

static double clock_seconds(clockid_t clock)
{
    struct timespec current;
    if (clock_gettime(clock, &current) != 0)
        exit(EXIT_FAILURE);
    return (double)current.tv_sec + (double)current.tv_nsec / 1000000000.0;
}

static double wall_seconds(void) { return clock_seconds(CLOCK_MONOTONIC); }
static double cpu_seconds(void) { return clock_seconds(CLOCK_THREAD_CPUTIME_ID); }
#endif

static bool advance(SdnesBoard *board, uint64_t transitions)
{
    uint64_t end = board->master_transition + transitions;
    while (board->master_transition < end) {
        unsigned int step = sdnes_board_next_action(board);
        uint64_t remaining = end - board->master_transition;
        if (step > remaining)
            step = (unsigned int)remaining;
        if (!sdnes_board_advance(board, step)) {
            fprintf(stderr, "Board fault %d at transition %" PRIu64 "\n",
                    (int)board->fault.kind, board->master_transition);
            return false;
        }
    }
    return true;
}

int main(int argc, char **argv)
{
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--poll-controller") != 0)) {
        fputs("Usage: core_benchmark [--poll-controller]\n", stderr);
        return EXIT_FAILURE;
    }
    const uint64_t warmup = 768000000;
    const uint64_t measured = 384000000;
    const char *workload = argc == 2 ? "poll-controller" : "render";
    SdnesCartridge *cartridge;
    if (sdnes_fixture_load(workload, &cartridge) != SDNES_CARTRIDGE_OK)
        return EXIT_FAILURE;
    SdnesBoard board;
    bool passed = sdnes_board_power(&board, cartridge, 0, true) && advance(&board, warmup);
    if (passed) {
        double start_cpu = cpu_seconds();
        double start_wall = wall_seconds();
        passed = advance(&board, measured);
        double wall = wall_seconds() - start_wall;
        double cpu = cpu_seconds() - start_cpu;
        double rate = (double)measured / wall;
        if (passed)
            printf("%s transitions=%" PRIu64 " settled=%" PRIu64 " wall=%.6f cpu=%.6f "
                   "transitions/s=%.0f native=%.3f%%\n", workload, measured,
                   board.master_transition, wall, cpu, rate, rate / (472500000.0 / 11.0) * 100.0);
    }
    sdnes_cartridge_free(cartridge);
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
