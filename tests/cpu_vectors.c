#include "cpu.h"

#include <stdio.h>
#include <stdlib.h>

enum { SCENARIOS_PER_OPCODE = 10000, ADDRESS_SPACE = 65536 };

/* Flat memory for one opcode file. A cell is valid only in the scenario
   which initialized or wrote it. The serial starts at 1. */
static uint8_t memory[ADDRESS_SPACE];
static uint16_t written_in_scenario[ADDRESS_SPACE];
static unsigned int opcode;
static uint16_t scenario;

static void fail(const char *reason)
{
    fprintf(stderr, "Opcode $%02x, scenario %u: %s\n", opcode, (unsigned int)scenario, reason);
    exit(EXIT_FAILURE);
}

static uint8_t read_byte(FILE *input)
{
    int byte = fgetc(input);
    if (byte == EOF)
        fail("incomplete vector stream");
    return (uint8_t)byte;
}

static uint16_t read_address(FILE *input)
{
    unsigned int low = read_byte(input);
    unsigned int high = read_byte(input);
    return (uint16_t)(low | (high << 8));
}

static void check_memory(FILE *input, bool initial)
{
    unsigned int count = read_byte(input);
    for (unsigned int cell = 0; cell < count; ++cell) {
        uint16_t address = read_address(input);
        uint8_t data = read_byte(input);
        if (initial) {
            if (written_in_scenario[address] == scenario)
                fail("duplicate initial memory address");
            memory[address] = data;
            written_in_scenario[address] = scenario;
        } else if (written_in_scenario[address] != scenario || memory[address] != data) {
            fprintf(stderr, "Final memory at $%04x differs.\n", (unsigned int)address);
            fail("final memory");
        }
    }
}

static void check_cycles(FILE *input, SdnesCpu *cpu)
{
    unsigned int count = read_byte(input);
    for (unsigned int cycle = 0; cycle < count; ++cycle) {
        uint16_t address = read_address(input);
        uint8_t data = read_byte(input);
        bool read = read_byte(input) != 0;

        if (cycle != 0 && cpu->cycle == CPU_FETCH_OPCODE)
            fail("CPU reached the next opcode early");
        if (cpu->bus_address != address || cpu->bus_read != read) {
            fprintf(stderr, "Cycle %u expected %s $%04x, got %s $%04x.\n", cycle + 1,
                    read ? "read" : "write", (unsigned int)address,
                    cpu->bus_read ? "read" : "write", (unsigned int)cpu->bus_address);
            fail("bus address or direction");
        }
        if (read) {
            if (written_in_scenario[address] != scenario || memory[address] != data)
                fail("read byte differs from flat fixture memory");
        } else {
            if (cpu->bus_write_data != data) {
                fprintf(stderr, "Cycle %u expected $%02x, got $%02x.\n", cycle + 1,
                        (unsigned int)data, (unsigned int)cpu->bus_write_data);
                fail("bus write data");
            }
            memory[address] = cpu->bus_write_data;
            written_in_scenario[address] = scenario;
        }
        sdnes_cpu_complete_cycle(cpu, read ? memory[address] : 0);
    }
}

static bool jams(void)
{
    switch (opcode) {
    case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52:
    case 0x62: case 0x72: case 0x92: case 0xb2: case 0xd2: case 0xf2:
        return true;
    default:
        return false;
    }
}

static void compare_scenario(FILE *input)
{
    SdnesCpu cpu;
    sdnes_cpu_power(&cpu);
    sdnes_cpu_fetch_at(&cpu, read_address(input));
    cpu.stack_pointer = read_byte(input);
    cpu.a = read_byte(input);
    cpu.x = read_byte(input);
    cpu.y = read_byte(input);
    cpu.status = read_byte(input) & CPU_STORED_STATUS_MASK;
    check_memory(input, true);
    if (written_in_scenario[cpu.pc] != scenario || memory[cpu.pc] != opcode)
        fail("initial opcode differs from the file opcode");

    check_cycles(input, &cpu);
    if (jams()) {
        if (cpu.cycle == CPU_FETCH_OPCODE || !cpu.bus_read || cpu.bus_address != 0xffff)
            fail("JAM failed to hold its $FFFF read after the recorded cycles");
    } else if (cpu.cycle != CPU_FETCH_OPCODE) {
        fail("CPU did not prepare the next opcode after the recorded cycles");
    }

    uint16_t pc = read_address(input);
    uint8_t stack = read_byte(input);
    uint8_t a = read_byte(input);
    uint8_t x = read_byte(input);
    uint8_t y = read_byte(input);
    uint8_t status = read_byte(input) & CPU_STORED_STATUS_MASK;
    if (cpu.pc != pc || cpu.stack_pointer != stack || cpu.a != a || cpu.x != x ||
        cpu.y != y || cpu.status != status)
        fail("final registers or stored status");
    check_memory(input, false);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fputs("Usage: cpu_vectors <packed-opcode-file>\n", stderr);
        return EXIT_FAILURE;
    }
    FILE *input = fopen(argv[1], "rb");
    if (input == NULL) {
        perror(argv[1]);
        return EXIT_FAILURE;
    }
    opcode = read_byte(input);
    for (scenario = 1; scenario <= SCENARIOS_PER_OPCODE; ++scenario)
        compare_scenario(input);
    if (fgetc(input) != EOF || ferror(input))
        fail("trailing vector data or file read error");
    if (fclose(input) != 0)
        return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
