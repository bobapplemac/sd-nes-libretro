#include "cpu.h"

#include <stdio.h>
#include <stdlib.h>

static void check(bool pass, const char *description)
{
    if (!pass) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static void read_cycle(SdnesCpu *cpu, uint16_t address, uint8_t data)
{
    if (!cpu->bus_read || cpu->bus_address != address) {
        fprintf(stderr, "Expected read $%04x, got %s $%04x.\n", (unsigned int)address,
                cpu->bus_read ? "read" : "write", (unsigned int)cpu->bus_address);
        exit(EXIT_FAILURE);
    }
    sdnes_cpu_complete_cycle(cpu, data);
}

static void write_cycle(SdnesCpu *cpu, uint16_t address, uint8_t data)
{
    if (cpu->bus_read || cpu->bus_address != address || cpu->bus_write_data != data) {
        fprintf(stderr, "Expected write $%02x to $%04x, got %s $%02x at $%04x.\n",
                (unsigned int)data, (unsigned int)address, cpu->bus_read ? "read" : "write",
                (unsigned int)cpu->bus_write_data, (unsigned int)cpu->bus_address);
        exit(EXIT_FAILURE);
    }
    sdnes_cpu_complete_cycle(cpu, 0);
}

static void check_reset_sequence(void)
{
    SdnesCpu cpu;
    sdnes_cpu_power(&cpu);
    sdnes_cpu_fetch_at(&cpu, 0xa209);
    cpu.a = 0x45;
    cpu.status = CPU_FLAG_DECIMAL;
    sdnes_cpu_sample_nmi(&cpu, false);
    sdnes_cpu_sample_irq(&cpu, false);
    sdnes_cpu_prepare_reset(&cpu);
    read_cycle(&cpu, 0xa209, 0x00);
    read_cycle(&cpu, 0xa209, 0x00);
    read_cycle(&cpu, 0x0100, 0xff);
    read_cycle(&cpu, 0x01ff, 0xff);
    read_cycle(&cpu, 0x01fe, 0xff);
    read_cycle(&cpu, 0xfffc, 0xe0);
    read_cycle(&cpu, 0xfffd, 0x87);
    check(cpu.cycle == CPU_FETCH_OPCODE && cpu.pc == 0x87e0 && cpu.bus_address == 0x87e0,
          "Reset vector selects the first opcode");
    check(cpu.a == 0x45 && cpu.stack_pointer == 0xfd &&
          cpu.status == (CPU_FLAG_DECIMAL | CPU_FLAG_INTERRUPT_DISABLE),
          "Reset preserves register state, decrements S three times and sets I");
    check(!cpu.nmi_edge_pending && !cpu.irq_level_sampled,
          "Entering reset clears sampled interrupts");
}

static void check_irq_and_nmi(void)
{
    SdnesCpu cpu;
    sdnes_cpu_power(&cpu);
    sdnes_cpu_fetch_at(&cpu, 0x8000);
    cpu.status = CPU_FLAG_INTERRUPT_DISABLE;
    cpu.stack_pointer = 0xff;
    sdnes_cpu_sample_irq(&cpu, false);
    read_cycle(&cpu, 0x8000, 0x58); /* CLI polls before clearing I. */
    read_cycle(&cpu, 0x8001, 0xea);
    check(cpu.accepted_interrupt == CPU_INTERRUPT_NONE && cpu.status == 0,
          "CLI does not accept IRQ at its own instruction boundary");

    read_cycle(&cpu, 0x8001, 0xea);
    check(cpu.accepted_interrupt == CPU_INTERRUPT_IRQ, "Following NOP accepts IRQ");
    sdnes_cpu_sample_irq(&cpu, true);
    read_cycle(&cpu, 0x8002, 0x23);
    read_cycle(&cpu, 0x8002, 0x23);
    read_cycle(&cpu, 0x8002, 0x23);
    write_cycle(&cpu, 0x01ff, 0x80);
    sdnes_cpu_sample_nmi(&cpu, false);
    write_cycle(&cpu, 0x01fe, 0x02);
    write_cycle(&cpu, 0x01fd, CPU_STATUS_STACK_ALWAYS_SET);
    read_cycle(&cpu, 0xfffa, 0x45);
    read_cycle(&cpu, 0xfffb, 0xa2);
    check(cpu.cycle == CPU_FETCH_OPCODE && cpu.pc == 0xa245 && !cpu.nmi_edge_pending,
          "An NMI edge before vector selection hijacks the accepted IRQ");
}

static void check_held_indexed_store(bool held)
{
    SdnesCpu cpu;
    sdnes_cpu_power(&cpu);
    cpu.x = 0xfe;
    cpu.y = 1;
    sdnes_cpu_fetch_at(&cpu, 0x8000);
    read_cycle(&cpu, 0x8000, 0x9e); /* SHX $12FF,Y */
    read_cycle(&cpu, 0x8001, 0xff);
    read_cycle(&cpu, 0x8002, 0x12);
    if (held)
        sdnes_cpu_hold_read(&cpu);
    read_cycle(&cpu, 0x1200, 0);
    write_cycle(&cpu, 0x1200, held ? 0xfe : 0x12);
    check(cpu.cycle == CPU_FETCH_OPCODE && cpu.bus_address == 0x8003,
          "Unstable indexed store returns to opcode fetch after its write");
}

int main(void)
{
    check_reset_sequence();
    check_irq_and_nmi();
    check_held_indexed_store(false);
    check_held_indexed_store(true);
    return EXIT_SUCCESS;
}
