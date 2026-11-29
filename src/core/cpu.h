#ifndef SDNES_CPU_H
#define SDNES_CPU_H

#include "cpu_opcode.h"

#include <stdbool.h>

typedef enum {
    CPU_FETCH_OPCODE,
    CPU_READ_IMPLIED,
    CPU_FETCH_ADDRESS_LOW_OR_OPERAND,
    CPU_FETCH_ABSOLUTE_HIGH,
    CPU_READ_UNINDEXED_ZERO_PAGE,
    CPU_READ_INDIRECT_LOW,
    CPU_READ_INDIRECT_HIGH,
    CPU_READ_TENTATIVE_INDEXED_ADDRESS,
    CPU_READ_OPERAND,
    CPU_WRITE_ORIGINAL_OPERAND,
    CPU_WRITE_RESULT,
    CPU_READ_BRANCH_NEXT_ADDRESS,
    CPU_READ_BRANCH_ACROSS_PAGE,
    CPU_READ_STACK_BEFORE_JSR_PUSH,
    CPU_PUSH_JSR_RETURN_HIGH,
    CPU_PUSH_JSR_RETURN_LOW,
    CPU_FETCH_JSR_TARGET_HIGH,
    CPU_PUSH_REGISTER,
    CPU_READ_STACK_BEFORE_PULL,
    CPU_PULL_REGISTER_OR_STATUS,
    CPU_PULL_RETURN_LOW,
    CPU_PULL_RETURN_HIGH,
    CPU_READ_RTS_RETURN_ADDRESS,
    CPU_PUSH_INTERRUPT_RETURN_HIGH,
    CPU_PUSH_INTERRUPT_RETURN_LOW,
    CPU_PUSH_INTERRUPT_STATUS,
    CPU_READ_INTERRUPT_VECTOR_LOW,
    CPU_READ_INTERRUPT_VECTOR_HIGH,
    CPU_READ_INTERRUPT_DISCARD,
    CPU_READ_RESET_FIRST_DISCARD,
    CPU_READ_RESET_SECOND_DISCARD,
    CPU_READ_RESET_STACK,
    CPU_READ_RESET_VECTOR_LOW,
    CPU_READ_RESET_VECTOR_HIGH,
    CPU_READ_JAM_FOLLOWING_ADDRESS,
    CPU_READ_JAM_FIRST_VECTOR_HIGH,
    CPU_READ_JAM_FIRST_VECTOR_LOW,
    CPU_READ_JAM_SECOND_VECTOR_LOW,
    CPU_READ_JAM_HELD_ADDRESS
} SdnesCpuCycle;

typedef enum {
    CPU_INTERRUPT_NONE,
    CPU_INTERRUPT_IRQ,
    CPU_INTERRUPT_NMI
} SdnesCpuInterrupt;

enum {
    CPU_FLAG_CARRY = 0x01,
    CPU_FLAG_ZERO = 0x02,
    CPU_FLAG_INTERRUPT_DISABLE = 0x04,
    CPU_FLAG_DECIMAL = 0x08,
    CPU_STATUS_STACK_BREAK = 0x10,
    CPU_STATUS_STACK_ALWAYS_SET = 0x20,
    CPU_FLAG_OVERFLOW = 0x40,
    CPU_FLAG_NEGATIVE = 0x80,
    CPU_STORED_STATUS_MASK = 0xcf
};

/* The processor prepares one read or write. The RP2A03G wrapper owns bus
   timing and chooses when the processor completes or repeats that cycle. */
typedef struct {
    uint8_t a;
    uint8_t x;
    uint8_t y;
    uint8_t stack_pointer;
    uint8_t status;
    uint16_t pc;

    SdnesCpuCycle cycle;
    SdnesOpcode instruction;
    uint8_t opcode;
    uint16_t bus_address;
    bool bus_read;
    uint8_t bus_write_data;
    uint8_t address_low;
    uint8_t zero_page_pointer;
    uint16_t effective_address;
    uint8_t original_operand;
    bool tentative_indexed_read_held;

    bool previous_nmi_n;
    bool nmi_edge_pending;
    bool irq_level_sampled;
    SdnesCpuInterrupt accepted_interrupt;
    SdnesCpuInterrupt interrupt_entry_source;
    bool interrupt_entry_from_brk;
    uint16_t interrupt_vector_address;
    uint8_t reset_stack_reads_remaining;
} SdnesCpu;

void sdnes_cpu_power(SdnesCpu *cpu);
void sdnes_cpu_prepare_reset(SdnesCpu *cpu);
void sdnes_cpu_fetch_at(SdnesCpu *cpu, uint16_t address);
void sdnes_cpu_sample_nmi(SdnesCpu *cpu, bool nmi_n);
void sdnes_cpu_sample_irq(SdnesCpu *cpu, bool irq_n);
void sdnes_cpu_hold_read(SdnesCpu *cpu);
void sdnes_cpu_complete_cycle(SdnesCpu *cpu, uint8_t read_data);

#endif
