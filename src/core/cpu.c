#include "cpu.h"
#include "cpu_alu.h"

#include <stdlib.h>

enum { NMI_VECTOR = 0xfffa, RESET_VECTOR = 0xfffc, IRQ_VECTOR = 0xfffe };

static uint16_t join_address(uint8_t low, uint8_t high)
{
    return (uint16_t)(((unsigned int)high << 8) | low);
}

static uint16_t with_page_of(uint16_t page, uint16_t address)
{
    return (uint16_t)((page & 0xff00u) | (address & 0x00ffu));
}

static uint16_t stack_address(const SdnesCpu *cpu)
{
    return (uint16_t)(0x0100u | cpu->stack_pointer);
}

static uint8_t stack_status(const SdnesCpu *cpu, bool software_push)
{
    return (uint8_t)(cpu->status | CPU_STATUS_STACK_ALWAYS_SET |
                     (software_push ? CPU_STATUS_STACK_BREAK : 0));
}

static void prepare_read(SdnesCpu *cpu, uint16_t address, SdnesCpuCycle cycle)
{
    cpu->bus_address = address;
    cpu->bus_read = true;
    cpu->bus_write_data = 0;
    cpu->cycle = cycle;
}

static void prepare_write(SdnesCpu *cpu, uint16_t address, uint8_t data, SdnesCpuCycle cycle)
{
    cpu->bus_address = address;
    cpu->bus_read = false;
    cpu->bus_write_data = data;
    cpu->cycle = cycle;
}

static void prepare_fetch(SdnesCpu *cpu)
{
    prepare_read(cpu, cpu->pc, CPU_FETCH_OPCODE);
}

void sdnes_cpu_fetch_at(SdnesCpu *cpu, uint16_t address)
{
    cpu->pc = address;
    prepare_fetch(cpu);
}

void sdnes_cpu_power(SdnesCpu *cpu)
{
    *cpu = (SdnesCpu){.bus_read = true, .previous_nmi_n = true};
}

void sdnes_cpu_sample_nmi(SdnesCpu *cpu, bool nmi_n)
{
    cpu->nmi_edge_pending |= cpu->previous_nmi_n && !nmi_n;
    cpu->previous_nmi_n = nmi_n;
}

void sdnes_cpu_sample_irq(SdnesCpu *cpu, bool irq_n)
{
    cpu->irq_level_sampled = !irq_n;
}

void sdnes_cpu_prepare_reset(SdnesCpu *cpu)
{
    cpu->nmi_edge_pending = false;
    cpu->previous_nmi_n = true;
    cpu->irq_level_sampled = false;
    cpu->accepted_interrupt = CPU_INTERRUPT_NONE;
    cpu->interrupt_entry_source = CPU_INTERRUPT_NONE;
    cpu->reset_stack_reads_remaining = 3;
    prepare_read(cpu, cpu->pc, CPU_READ_RESET_FIRST_DISCARD);
}

void sdnes_cpu_hold_read(SdnesCpu *cpu)
{
    if (cpu->cycle == CPU_READ_TENTATIVE_INDEXED_ADDRESS)
        cpu->tentative_indexed_read_held = true;
}

static bool stores_register(SdnesOperation operation)
{
    switch (operation) {
    case OP_STA: case OP_STX: case OP_STY: case OP_SAX:
    case OP_AHX: case OP_TAS: case OP_SHY: case OP_SHX:
        return true;
    default:
        return false;
    }
}

static bool modifies_memory(SdnesOperation operation)
{
    switch (operation) {
    case OP_ASL: case OP_ROL: case OP_LSR: case OP_ROR: case OP_DEC: case OP_INC:
    case OP_SLO: case OP_RLA: case OP_SRE: case OP_RRA: case OP_DCP: case OP_ISC:
        return true;
    default:
        return false;
    }
}

static uint8_t register_store_byte(const SdnesCpu *cpu)
{
    switch (cpu->instruction.operation) {
    case OP_STA: return cpu->a;
    case OP_STX: return cpu->x;
    case OP_STY: return cpu->y;
    case OP_SAX: return cpu->a & cpu->x;
    default: abort();
    }
}

static void prepare_memory_access(SdnesCpu *cpu, uint16_t address)
{
    cpu->effective_address = address;
    if (stores_register(cpu->instruction.operation))
        prepare_write(cpu, address, register_store_byte(cpu), CPU_WRITE_RESULT);
    else
        prepare_read(cpu, address, CPU_READ_OPERAND);
}

static void prepare_indexed_access(SdnesCpu *cpu, uint16_t base, uint8_t index)
{
    cpu->tentative_indexed_read_held = false;
    cpu->effective_address = (uint16_t)((unsigned int)base + index);
    /* The low adder supplies the tentative address before carry reaches the page. */
    prepare_read(cpu, with_page_of(base, cpu->effective_address),
                 CPU_READ_TENTATIVE_INDEXED_ADDRESS);
}

static void prepare_unstable_store(SdnesCpu *cpu)
{
    SdnesOperation operation = cpu->instruction.operation;
    uint8_t source = cpu->a & cpu->x;
    if (operation == OP_SHX)
        source = cpu->x;
    else if (operation == OP_SHY)
        source = cpu->y;
    else if (operation == OP_TAS)
        cpu->stack_pointer = source;

    /* The tentative address still carries the original page after a crossing. */
    uint8_t incremented_base_page = (uint8_t)((cpu->bus_address >> 8) + 1u);
    uint8_t masked_source = source & incremented_base_page;
    uint16_t address = cpu->effective_address;
    if (cpu->bus_address != address)
        address = join_address((uint8_t)address, masked_source);
    uint8_t data = cpu->tentative_indexed_read_held ? source : masked_source;
    prepare_write(cpu, address, data, CPU_WRITE_RESULT);
}

static void apply_operand_and_fetch(SdnesCpu *cpu, uint8_t operand)
{
    sdnes_cpu_apply_operand(cpu, operand);
    prepare_fetch(cpu);
}

static void complete_tentative_read(SdnesCpu *cpu, uint8_t data)
{
    SdnesOperation operation = cpu->instruction.operation;
    if (operation == OP_AHX || operation == OP_TAS || operation == OP_SHY || operation == OP_SHX)
        prepare_unstable_store(cpu);
    else if (stores_register(operation))
        prepare_write(cpu, cpu->effective_address, register_store_byte(cpu), CPU_WRITE_RESULT);
    else if (modifies_memory(operation) || cpu->bus_address != cpu->effective_address)
        prepare_read(cpu, cpu->effective_address, CPU_READ_OPERAND);
    else
        apply_operand_and_fetch(cpu, data);
}

static bool branch_taken(const SdnesCpu *cpu)
{
    switch (cpu->instruction.operation) {
    case OP_BCC: return (cpu->status & CPU_FLAG_CARRY) == 0;
    case OP_BCS: return (cpu->status & CPU_FLAG_CARRY) != 0;
    case OP_BEQ: return (cpu->status & CPU_FLAG_ZERO) != 0;
    case OP_BMI: return (cpu->status & CPU_FLAG_NEGATIVE) != 0;
    case OP_BNE: return (cpu->status & CPU_FLAG_ZERO) == 0;
    case OP_BPL: return (cpu->status & CPU_FLAG_NEGATIVE) == 0;
    case OP_BVC: return (cpu->status & CPU_FLAG_OVERFLOW) == 0;
    case OP_BVS: return (cpu->status & CPU_FLAG_OVERFLOW) != 0;
    default: abort();
    }
}

static void latch_operand_or_address_low(SdnesCpu *cpu, uint8_t data)
{
    cpu->pc = (uint16_t)(cpu->pc + 1u);
    switch (cpu->instruction.addressing) {
    case ADDR_IMMEDIATE:
        apply_operand_and_fetch(cpu, data);
        break;
    case ADDR_RELATIVE:
        if (branch_taken(cpu)) {
            int displacement = data < 0x80u ? data : (int)data - 256;
            cpu->effective_address = (uint16_t)((int32_t)cpu->pc + displacement);
            prepare_read(cpu, cpu->pc, CPU_READ_BRANCH_NEXT_ADDRESS);
        } else {
            prepare_fetch(cpu);
        }
        break;
    case ADDR_ZERO_PAGE:
        prepare_memory_access(cpu, data);
        break;
    case ADDR_ZERO_PAGE_X:
    case ADDR_ZERO_PAGE_Y:
    case ADDR_INDEXED_INDIRECT_X:
        cpu->zero_page_pointer = data;
        /* Expose the dummy read before indexing the low byte. */
        prepare_read(cpu, cpu->zero_page_pointer, CPU_READ_UNINDEXED_ZERO_PAGE);
        break;
    case ADDR_INDIRECT_INDEXED_Y:
        cpu->zero_page_pointer = data;
        prepare_read(cpu, cpu->zero_page_pointer, CPU_READ_INDIRECT_LOW);
        break;
    default:
        cpu->address_low = data;
        if (cpu->instruction.operation == OP_JSR)
            prepare_read(cpu, stack_address(cpu), CPU_READ_STACK_BEFORE_JSR_PUSH);
        else
            prepare_read(cpu, cpu->pc, CPU_FETCH_ABSOLUTE_HIGH);
        break;
    }
}

static void latch_absolute_high(SdnesCpu *cpu, uint8_t data)
{
    cpu->pc = (uint16_t)(cpu->pc + 1u);
    uint16_t base = join_address(cpu->address_low, data);
    switch (cpu->instruction.addressing) {
    case ADDR_INDIRECT:
        cpu->effective_address = base;
        prepare_read(cpu, base, CPU_READ_INDIRECT_LOW);
        break;
    case ADDR_ABSOLUTE_X:
        prepare_indexed_access(cpu, base, cpu->x);
        break;
    case ADDR_ABSOLUTE_Y:
        prepare_indexed_access(cpu, base, cpu->y);
        break;
    default:
        if (cpu->instruction.operation == OP_JMP)
            sdnes_cpu_fetch_at(cpu, base);
        else
            prepare_memory_access(cpu, base);
        break;
    }
}

static void complete_zero_page_index(SdnesCpu *cpu)
{
    SdnesAddressing addressing = cpu->instruction.addressing;
    uint8_t index = addressing == ADDR_ZERO_PAGE_Y ? cpu->y : cpu->x;
    uint8_t indexed_address = (uint8_t)(cpu->zero_page_pointer + index);
    if (addressing == ADDR_INDEXED_INDIRECT_X) {
        cpu->zero_page_pointer = indexed_address;
        prepare_read(cpu, indexed_address, CPU_READ_INDIRECT_LOW);
    } else {
        prepare_memory_access(cpu, indexed_address);
    }
}

static void latch_indirect_low(SdnesCpu *cpu, uint8_t data)
{
    cpu->address_low = data;
    /* Zero-page pointers and indirect JMP read the high byte within the old page. */
    uint16_t high_byte_address = (uint8_t)(cpu->zero_page_pointer + 1u);
    if (cpu->instruction.addressing == ADDR_INDIRECT)
        high_byte_address = with_page_of(cpu->effective_address,
                                        (uint16_t)(cpu->effective_address + 1u));
    prepare_read(cpu, high_byte_address, CPU_READ_INDIRECT_HIGH);
}

static void latch_indirect_high(SdnesCpu *cpu, uint8_t data)
{
    uint16_t pointed_address = join_address(cpu->address_low, data);
    if (cpu->instruction.addressing == ADDR_INDIRECT)
        sdnes_cpu_fetch_at(cpu, pointed_address);
    else if (cpu->instruction.addressing == ADDR_INDIRECT_INDEXED_Y)
        prepare_indexed_access(cpu, pointed_address, cpu->y);
    else
        prepare_memory_access(cpu, pointed_address);
}

static void prepare_interrupt_return_high(SdnesCpu *cpu)
{
    if (cpu->interrupt_entry_from_brk)
        cpu->interrupt_entry_source = CPU_INTERRUPT_NONE;
    prepare_write(cpu, stack_address(cpu), (uint8_t)(cpu->pc >> 8), CPU_PUSH_INTERRUPT_RETURN_HIGH);
}

static void complete_implied_read(SdnesCpu *cpu)
{
    if (cpu->instruction.addressing == ADDR_ACCUMULATOR) {
        cpu->a = sdnes_cpu_modify_operand(cpu, cpu->a);
        prepare_fetch(cpu);
        return;
    }

    switch (cpu->instruction.operation) {
    case OP_BRK:
        cpu->pc = (uint16_t)(cpu->pc + 1u); /* Skip the padding byte. */
        cpu->interrupt_entry_from_brk = true;
        prepare_interrupt_return_high(cpu);
        return;
    case OP_PHA:
        prepare_write(cpu, stack_address(cpu), cpu->a, CPU_PUSH_REGISTER);
        return;
    case OP_PHP:
        prepare_write(cpu, stack_address(cpu), stack_status(cpu, true), CPU_PUSH_REGISTER);
        return;
    case OP_PLA: case OP_PLP: case OP_RTI: case OP_RTS:
        prepare_read(cpu, stack_address(cpu), CPU_READ_STACK_BEFORE_PULL);
        return;
    case OP_CLC: sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, false); break;
    case OP_CLD: sdnes_cpu_set_flag(cpu, CPU_FLAG_DECIMAL, false); break;
    case OP_CLI: sdnes_cpu_set_flag(cpu, CPU_FLAG_INTERRUPT_DISABLE, false); break;
    case OP_CLV: sdnes_cpu_set_flag(cpu, CPU_FLAG_OVERFLOW, false); break;
    case OP_DEX: cpu->x = sdnes_cpu_set_nz(cpu, (uint8_t)(cpu->x - 1u)); break;
    case OP_DEY: cpu->y = sdnes_cpu_set_nz(cpu, (uint8_t)(cpu->y - 1u)); break;
    case OP_INX: cpu->x = sdnes_cpu_set_nz(cpu, (uint8_t)(cpu->x + 1u)); break;
    case OP_INY: cpu->y = sdnes_cpu_set_nz(cpu, (uint8_t)(cpu->y + 1u)); break;
    case OP_NOP: break;
    case OP_SEC: sdnes_cpu_set_flag(cpu, CPU_FLAG_CARRY, true); break;
    case OP_SED: sdnes_cpu_set_flag(cpu, CPU_FLAG_DECIMAL, true); break;
    case OP_SEI: sdnes_cpu_set_flag(cpu, CPU_FLAG_INTERRUPT_DISABLE, true); break;
    case OP_TAX: cpu->x = sdnes_cpu_set_nz(cpu, cpu->a); break;
    case OP_TAY: cpu->y = sdnes_cpu_set_nz(cpu, cpu->a); break;
    case OP_TSX: cpu->x = sdnes_cpu_set_nz(cpu, cpu->stack_pointer); break;
    case OP_TXA: cpu->a = sdnes_cpu_set_nz(cpu, cpu->x); break;
    case OP_TXS: cpu->stack_pointer = cpu->x; break;
    case OP_TYA: cpu->a = sdnes_cpu_set_nz(cpu, cpu->y); break;
    default: abort();
    }
    prepare_fetch(cpu);
}

static bool next_cycle_polls_interrupt(const SdnesCpu *cpu)
{
    SdnesOperation operation = cpu->instruction.operation;
    SdnesAddressing addressing = cpu->instruction.addressing;
    switch (cpu->cycle) {
    case CPU_READ_IMPLIED:
        return operation != OP_BRK && operation != OP_PHA && operation != OP_PHP &&
               operation != OP_PLA && operation != OP_PLP && operation != OP_RTI &&
               operation != OP_RTS;
    case CPU_FETCH_ADDRESS_LOW_OR_OPERAND:
        return addressing == ADDR_IMMEDIATE || addressing == ADDR_RELATIVE;
    case CPU_FETCH_ABSOLUTE_HIGH:
        return operation == OP_JMP && addressing == ADDR_ABSOLUTE;
    case CPU_READ_INDIRECT_HIGH:
        return addressing == ADDR_INDIRECT;
    case CPU_READ_TENTATIVE_INDEXED_ADDRESS:
        return !stores_register(operation) && !modifies_memory(operation) &&
               cpu->bus_address == cpu->effective_address;
    case CPU_READ_OPERAND:
        return !modifies_memory(operation);
    case CPU_WRITE_RESULT: case CPU_READ_BRANCH_ACROSS_PAGE: case CPU_FETCH_JSR_TARGET_HIGH:
    case CPU_PUSH_REGISTER: case CPU_READ_RTS_RETURN_ADDRESS:
        return true;
    case CPU_PULL_REGISTER_OR_STATUS:
        return operation != OP_RTI;
    case CPU_PULL_RETURN_HIGH:
        return operation == OP_RTI;
    default:
        return false;
    }
}

static void poll_interrupt(SdnesCpu *cpu)
{
    /* The closing pin sample applies to the cycle just prepared. CLI, SEI and
       PLP have yet to change I when they reach this poll. */
    if (!next_cycle_polls_interrupt(cpu))
        return;
    if (cpu->nmi_edge_pending)
        cpu->accepted_interrupt = CPU_INTERRUPT_NMI;
    else if (cpu->accepted_interrupt == CPU_INTERRUPT_NONE && cpu->irq_level_sampled &&
             (cpu->status & CPU_FLAG_INTERRUPT_DISABLE) == 0)
        cpu->accepted_interrupt = CPU_INTERRUPT_IRQ;
}

static void complete_fetch(SdnesCpu *cpu, uint8_t data)
{
    if (cpu->accepted_interrupt != CPU_INTERRUPT_NONE) {
        cpu->interrupt_entry_source = cpu->accepted_interrupt;
        cpu->accepted_interrupt = CPU_INTERRUPT_NONE;
        cpu->interrupt_entry_from_brk = false;
        cpu->opcode = 0;
        /* Accepted IRQ/NMI discards the opcode and reads the same PC again. */
        prepare_read(cpu, cpu->pc, CPU_READ_INTERRUPT_DISCARD);
        return;
    }

    cpu->opcode = data;
    cpu->pc = (uint16_t)(cpu->pc + 1u);
    cpu->instruction = sdnes_cpu_decode(data);
    SdnesAddressing addressing = cpu->instruction.addressing;
    if (cpu->instruction.operation == OP_JAM)
        prepare_read(cpu, cpu->pc, CPU_READ_JAM_FOLLOWING_ADDRESS);
    else if (addressing == ADDR_IMPLIED || addressing == ADDR_ACCUMULATOR)
        prepare_read(cpu, cpu->pc, CPU_READ_IMPLIED);
    else
        prepare_read(cpu, cpu->pc, CPU_FETCH_ADDRESS_LOW_OR_OPERAND);
}

static void select_interrupt_vector(SdnesCpu *cpu)
{
    if (cpu->nmi_edge_pending || cpu->interrupt_entry_source == CPU_INTERRUPT_NMI) {
        cpu->interrupt_vector_address = NMI_VECTOR;
        cpu->nmi_edge_pending = false;
    } else {
        cpu->interrupt_vector_address = IRQ_VECTOR;
    }
    cpu->interrupt_entry_source = CPU_INTERRUPT_NONE;
}

static void complete_stack_cycle(SdnesCpu *cpu, uint8_t data)
{
    SdnesOperation operation = cpu->instruction.operation;
    switch (cpu->cycle) {
    case CPU_READ_STACK_BEFORE_JSR_PUSH:
        /* PC still points to JSR's high operand during the return-address push. */
        prepare_write(cpu, stack_address(cpu), (uint8_t)(cpu->pc >> 8), CPU_PUSH_JSR_RETURN_HIGH);
        break;
    case CPU_PUSH_JSR_RETURN_HIGH:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        prepare_write(cpu, stack_address(cpu), (uint8_t)cpu->pc, CPU_PUSH_JSR_RETURN_LOW);
        break;
    case CPU_PUSH_JSR_RETURN_LOW:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        prepare_read(cpu, cpu->pc, CPU_FETCH_JSR_TARGET_HIGH);
        break;
    case CPU_FETCH_JSR_TARGET_HIGH:
        sdnes_cpu_fetch_at(cpu, join_address(cpu->address_low, data));
        break;
    case CPU_PUSH_REGISTER:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        prepare_fetch(cpu);
        break;
    case CPU_READ_STACK_BEFORE_PULL:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer + 1u);
        prepare_read(cpu, stack_address(cpu),
                     operation == OP_RTS ? CPU_PULL_RETURN_LOW : CPU_PULL_REGISTER_OR_STATUS);
        break;
    case CPU_PULL_REGISTER_OR_STATUS:
        if (operation == OP_PLA)
            cpu->a = sdnes_cpu_set_nz(cpu, data);
        else
            cpu->status = data & CPU_STORED_STATUS_MASK;
        if (operation == OP_RTI) {
            cpu->stack_pointer = (uint8_t)(cpu->stack_pointer + 1u);
            prepare_read(cpu, stack_address(cpu), CPU_PULL_RETURN_LOW);
        } else {
            prepare_fetch(cpu);
        }
        break;
    case CPU_PULL_RETURN_LOW:
        cpu->address_low = data;
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer + 1u);
        prepare_read(cpu, stack_address(cpu), CPU_PULL_RETURN_HIGH);
        break;
    case CPU_PULL_RETURN_HIGH:
        cpu->pc = join_address(cpu->address_low, data);
        if (operation == OP_RTS)
            prepare_read(cpu, cpu->pc, CPU_READ_RTS_RETURN_ADDRESS);
        else
            prepare_fetch(cpu);
        break;
    case CPU_READ_RTS_RETURN_ADDRESS:
        cpu->pc = (uint16_t)(cpu->pc + 1u);
        prepare_fetch(cpu);
        break;
    case CPU_PUSH_INTERRUPT_RETURN_HIGH:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        prepare_write(cpu, stack_address(cpu), (uint8_t)cpu->pc, CPU_PUSH_INTERRUPT_RETURN_LOW);
        break;
    case CPU_PUSH_INTERRUPT_RETURN_LOW:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        select_interrupt_vector(cpu);
        prepare_write(cpu, stack_address(cpu), stack_status(cpu, cpu->interrupt_entry_from_brk),
                      CPU_PUSH_INTERRUPT_STATUS);
        break;
    case CPU_PUSH_INTERRUPT_STATUS:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        sdnes_cpu_set_flag(cpu, CPU_FLAG_INTERRUPT_DISABLE, true);
        prepare_read(cpu, cpu->interrupt_vector_address, CPU_READ_INTERRUPT_VECTOR_LOW);
        break;
    case CPU_READ_INTERRUPT_VECTOR_LOW:
        cpu->address_low = data;
        prepare_read(cpu, (uint16_t)(cpu->interrupt_vector_address + 1u), CPU_READ_INTERRUPT_VECTOR_HIGH);
        break;
    case CPU_READ_INTERRUPT_VECTOR_HIGH:
        sdnes_cpu_fetch_at(cpu, join_address(cpu->address_low, data));
        break;
    default:
        abort();
    }
}

static void complete_reset_cycle(SdnesCpu *cpu, uint8_t data)
{
    switch (cpu->cycle) {
    case CPU_READ_RESET_FIRST_DISCARD:
        prepare_read(cpu, cpu->pc, CPU_READ_RESET_SECOND_DISCARD);
        break;
    case CPU_READ_RESET_SECOND_DISCARD:
        prepare_read(cpu, stack_address(cpu), CPU_READ_RESET_STACK);
        break;
    case CPU_READ_RESET_STACK:
        cpu->stack_pointer = (uint8_t)(cpu->stack_pointer - 1u);
        if (--cpu->reset_stack_reads_remaining != 0) {
            prepare_read(cpu, stack_address(cpu), CPU_READ_RESET_STACK);
        } else {
            sdnes_cpu_set_flag(cpu, CPU_FLAG_INTERRUPT_DISABLE, true);
            prepare_read(cpu, RESET_VECTOR, CPU_READ_RESET_VECTOR_LOW);
        }
        break;
    case CPU_READ_RESET_VECTOR_LOW:
        cpu->address_low = data;
        prepare_read(cpu, RESET_VECTOR + 1, CPU_READ_RESET_VECTOR_HIGH);
        break;
    case CPU_READ_RESET_VECTOR_HIGH:
        sdnes_cpu_fetch_at(cpu, join_address(cpu->address_low, data));
        break;
    default:
        abort();
    }
}

void sdnes_cpu_complete_cycle(SdnesCpu *cpu, uint8_t read_data)
{
    switch (cpu->cycle) {
    case CPU_FETCH_OPCODE:
        complete_fetch(cpu, read_data);
        break;
    case CPU_READ_IMPLIED:
        complete_implied_read(cpu);
        break;
    case CPU_FETCH_ADDRESS_LOW_OR_OPERAND:
        latch_operand_or_address_low(cpu, read_data);
        break;
    case CPU_FETCH_ABSOLUTE_HIGH:
        latch_absolute_high(cpu, read_data);
        break;
    case CPU_READ_UNINDEXED_ZERO_PAGE:
        complete_zero_page_index(cpu);
        break;
    case CPU_READ_INDIRECT_LOW:
        latch_indirect_low(cpu, read_data);
        break;
    case CPU_READ_INDIRECT_HIGH:
        latch_indirect_high(cpu, read_data);
        break;
    case CPU_READ_TENTATIVE_INDEXED_ADDRESS:
        complete_tentative_read(cpu, read_data);
        break;
    case CPU_READ_OPERAND:
        if (modifies_memory(cpu->instruction.operation)) {
            cpu->original_operand = read_data;
            prepare_write(cpu, cpu->effective_address, read_data, CPU_WRITE_ORIGINAL_OPERAND);
        } else {
            apply_operand_and_fetch(cpu, read_data);
        }
        break;
    case CPU_WRITE_ORIGINAL_OPERAND: {
        uint8_t modified = sdnes_cpu_modify_operand(cpu, cpu->original_operand);
        prepare_write(cpu, cpu->effective_address, modified, CPU_WRITE_RESULT);
        break;
    }
    case CPU_WRITE_RESULT:
        prepare_fetch(cpu);
        break;
    case CPU_READ_BRANCH_NEXT_ADDRESS: {
        uint16_t tentative = with_page_of(cpu->pc, cpu->effective_address);
        if (tentative == cpu->effective_address)
            sdnes_cpu_fetch_at(cpu, cpu->effective_address);
        else
            prepare_read(cpu, tentative, CPU_READ_BRANCH_ACROSS_PAGE);
        break;
    }
    case CPU_READ_BRANCH_ACROSS_PAGE:
        sdnes_cpu_fetch_at(cpu, cpu->effective_address);
        break;
    case CPU_READ_INTERRUPT_DISCARD:
        prepare_interrupt_return_high(cpu);
        break;
    case CPU_READ_RESET_FIRST_DISCARD: case CPU_READ_RESET_SECOND_DISCARD:
    case CPU_READ_RESET_STACK: case CPU_READ_RESET_VECTOR_LOW: case CPU_READ_RESET_VECTOR_HIGH:
        complete_reset_cycle(cpu, read_data);
        break;
    /* JAM continues to publish bus reads while the instruction sequencer locks. */
    case CPU_READ_JAM_FOLLOWING_ADDRESS:
        prepare_read(cpu, 0xffff, CPU_READ_JAM_FIRST_VECTOR_HIGH);
        break;
    case CPU_READ_JAM_FIRST_VECTOR_HIGH:
        prepare_read(cpu, 0xfffe, CPU_READ_JAM_FIRST_VECTOR_LOW);
        break;
    case CPU_READ_JAM_FIRST_VECTOR_LOW:
        prepare_read(cpu, 0xfffe, CPU_READ_JAM_SECOND_VECTOR_LOW);
        break;
    case CPU_READ_JAM_SECOND_VECTOR_LOW:
        prepare_read(cpu, 0xffff, CPU_READ_JAM_HELD_ADDRESS);
        break;
    case CPU_READ_JAM_HELD_ADDRESS:
        break;
    default:
        complete_stack_cycle(cpu, read_data);
        break;
    }
    poll_interrupt(cpu);
}
