#include "cpu_alu.h"

#include <stdlib.h>

void sdnes_cpu_set_flag(SdnesCpu *cpu, uint8_t flag, bool set)
{
    if (set)
        cpu->status |= flag;
    else
        cpu->status &= (uint8_t)~flag;
}

uint8_t sdnes_cpu_set_nz(SdnesCpu *cpu, uint8_t value)
{
    sdnes_cpu_set_flag(cpu, CPU_FLAG_NEGATIVE, (value & 0x80u) != 0);
    sdnes_cpu_set_flag(cpu, CPU_FLAG_ZERO, value == 0);
    return value;
}

static void add_binary(SdnesCpu *cpu, uint8_t operand)
{
    /* RP2A03G stores D but the ALU has no decimal correction. */
    unsigned int carry = (cpu->status & CPU_FLAG_CARRY) != 0 ? 1u : 0u;
    unsigned int sum = (unsigned int)cpu->a + operand + carry;
    uint8_t result = (uint8_t)sum;
    bool overflow = ((cpu->a ^ result) & (operand ^ result) & 0x80u) != 0;
    sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, sum > UINT8_MAX);
    sdnes_cpu_set_flag(cpu, CPU_FLAG_OVERFLOW, overflow);
    cpu->a = sdnes_cpu_set_nz(cpu, result);
}

static void compare(SdnesCpu *cpu, uint8_t value, uint8_t operand)
{
    sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, value >= operand);
    sdnes_cpu_set_nz(cpu, (uint8_t)(value - operand));
}

static uint8_t shift_left(SdnesCpu *cpu, uint8_t value, bool rotate)
{
    unsigned int carry_in = rotate && (cpu->status & CPU_FLAG_CARRY) != 0 ? 1u : 0u;
    sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, (value & 0x80u) != 0);
    return sdnes_cpu_set_nz(cpu, (uint8_t)(((unsigned int)value << 1) | carry_in));
}

static uint8_t shift_right(SdnesCpu *cpu, uint8_t value, bool rotate)
{
    unsigned int high_in = rotate && (cpu->status & CPU_FLAG_CARRY) != 0 ? 0x80u : 0u;
    sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, (value & 1u) != 0);
    return sdnes_cpu_set_nz(cpu, (uint8_t)((value >> 1) | high_in));
}

void sdnes_cpu_apply_operand(SdnesCpu *cpu, uint8_t operand)
{
    /* ANE and LXA share the reference's fixed analog-sensitive input mask. */
    enum { UNSTABLE_IMMEDIATE_MASK = 0xee };
    switch (cpu->instruction.operation) {
    case OP_ADC:
        add_binary(cpu, operand);
        break;
    case OP_SBC:
        /* SBC adds the one's complement. Outgoing carry means no borrow. */
        add_binary(cpu, (uint8_t)~operand);
        break;
    case OP_AND:
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a & operand);
        break;
    case OP_ORA:
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a | operand);
        break;
    case OP_EOR:
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a ^ operand);
        break;
    case OP_BIT:
        sdnes_cpu_set_flag(cpu, CPU_FLAG_NEGATIVE, (operand & 0x80u) != 0);
        sdnes_cpu_set_flag(cpu, CPU_FLAG_OVERFLOW, (operand & 0x40u) != 0);
        sdnes_cpu_set_flag(cpu, CPU_FLAG_ZERO, (operand & cpu->a) == 0);
        break;
    case OP_CMP:
        compare(cpu, cpu->a, operand);
        break;
    case OP_CPX:
        compare(cpu, cpu->x, operand);
        break;
    case OP_CPY:
        compare(cpu, cpu->y, operand);
        break;
    case OP_LDA:
        cpu->a = sdnes_cpu_set_nz(cpu, operand);
        break;
    case OP_LDX:
        cpu->x = sdnes_cpu_set_nz(cpu, operand);
        break;
    case OP_LDY:
        cpu->y = sdnes_cpu_set_nz(cpu, operand);
        break;
    case OP_LAX:
        cpu->x = operand;
        cpu->a = sdnes_cpu_set_nz(cpu, operand);
        break;
    case OP_LAS:
        cpu->stack_pointer &= operand;
        cpu->x = cpu->stack_pointer;
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->stack_pointer);
        break;
    case OP_ANC:
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a & operand);
        sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, (cpu->status & CPU_FLAG_NEGATIVE) != 0);
        break;
    case OP_ALR:
        cpu->a = shift_right(cpu, cpu->a & operand, false);
        break;
    case OP_ARR: {
        cpu->a = shift_right(cpu, cpu->a & operand, true);
        /* ARR replaces the rotate carry and uses adjacent bits to set V. */
        bool bit6 = (cpu->a & 0x40u) != 0;
        bool bit5 = (cpu->a & 0x20u) != 0;
        sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, bit6);
        sdnes_cpu_set_flag(cpu, CPU_FLAG_OVERFLOW, bit6 != bit5);
        break;
    }
    case OP_ANE:
        cpu->a = sdnes_cpu_set_nz(cpu, (cpu->a | UNSTABLE_IMMEDIATE_MASK) & cpu->x & operand);
        break;
    case OP_LXA:
        cpu->x = (cpu->a | UNSTABLE_IMMEDIATE_MASK) & operand;
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->x);
        break;
    case OP_AXS: {
        int difference = (cpu->a & cpu->x) - operand;
        sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, difference >= 0);
        cpu->x = sdnes_cpu_set_nz(cpu, (uint8_t)difference);
        break;
    }
    case OP_NOP:
        break;
    default:
        abort();
    }
}

uint8_t sdnes_cpu_modify_operand(SdnesCpu *cpu, uint8_t operand)
{
    uint8_t modified;
    switch (cpu->instruction.operation) {
    case OP_ASL:
        return shift_left(cpu, operand, false);
    case OP_LSR:
        return shift_right(cpu, operand, false);
    case OP_ROL:
        return shift_left(cpu, operand, true);
    case OP_ROR:
        return shift_right(cpu, operand, true);
    case OP_DEC:
        return sdnes_cpu_set_nz(cpu, (uint8_t)(operand - 1u));
    case OP_INC:
        return sdnes_cpu_set_nz(cpu, (uint8_t)(operand + 1u));
    case OP_SLO:
        modified = shift_left(cpu, operand, false);
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a | modified);
        return modified;
    case OP_RLA:
        modified = shift_left(cpu, operand, true);
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a & modified);
        return modified;
    case OP_SRE:
        modified = shift_right(cpu, operand, false);
        cpu->a = sdnes_cpu_set_nz(cpu, cpu->a ^ modified);
        return modified;
    case OP_RRA:
        modified = shift_right(cpu, operand, true);
        add_binary(cpu, modified);
        return modified;
    case OP_DCP:
        modified = (uint8_t)(operand - 1u);
        compare(cpu, cpu->a, modified);
        return modified;
    case OP_ISC:
        modified = (uint8_t)(operand + 1u);
        add_binary(cpu, (uint8_t)~modified);
        return modified;
    default:
        abort();
    }
}
