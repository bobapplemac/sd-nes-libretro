#include "cpu_opcode.h"

#include <stdlib.h>

SdnesOpcode sdnes_cpu_decode(uint8_t opcode)
{
    /* Both cc=01 and cc=11 normally encode the addressing path in bbb. */
    static const SdnesAddressing group_addressing[8] = {
        ADDR_INDEXED_INDIRECT_X, ADDR_ZERO_PAGE, ADDR_IMMEDIATE, ADDR_ABSOLUTE,
        ADDR_INDIRECT_INDEXED_Y, ADDR_ZERO_PAGE_X, ADDR_ABSOLUTE_Y, ADDR_ABSOLUTE_X
    };
    static const SdnesOperation group_one[8] = {
        OP_ORA, OP_AND, OP_EOR, OP_ADC, OP_STA, OP_LDA, OP_CMP, OP_SBC
    };
    static const SdnesOperation group_three[8] = {
        OP_SLO, OP_RLA, OP_SRE, OP_RRA, OP_SAX, OP_LAX, OP_DCP, OP_ISC
    };
    unsigned int operation_row = opcode >> 5;
    unsigned int address_column = (opcode >> 2) & 7u;
    if ((opcode & 3u) == 1u && opcode != 0x89)
        return (SdnesOpcode){group_one[operation_row], group_addressing[address_column]};

    switch (opcode) {
    case 0x06: return (SdnesOpcode){OP_ASL, ADDR_ZERO_PAGE};
    case 0x0a: return (SdnesOpcode){OP_ASL, ADDR_ACCUMULATOR};
    case 0x0e: return (SdnesOpcode){OP_ASL, ADDR_ABSOLUTE};
    case 0x16: return (SdnesOpcode){OP_ASL, ADDR_ZERO_PAGE_X};
    case 0x1e: return (SdnesOpcode){OP_ASL, ADDR_ABSOLUTE_X};
    case 0x26: return (SdnesOpcode){OP_ROL, ADDR_ZERO_PAGE};
    case 0x2a: return (SdnesOpcode){OP_ROL, ADDR_ACCUMULATOR};
    case 0x2e: return (SdnesOpcode){OP_ROL, ADDR_ABSOLUTE};
    case 0x36: return (SdnesOpcode){OP_ROL, ADDR_ZERO_PAGE_X};
    case 0x3e: return (SdnesOpcode){OP_ROL, ADDR_ABSOLUTE_X};
    case 0x46: return (SdnesOpcode){OP_LSR, ADDR_ZERO_PAGE};
    case 0x4a: return (SdnesOpcode){OP_LSR, ADDR_ACCUMULATOR};
    case 0x4e: return (SdnesOpcode){OP_LSR, ADDR_ABSOLUTE};
    case 0x56: return (SdnesOpcode){OP_LSR, ADDR_ZERO_PAGE_X};
    case 0x5e: return (SdnesOpcode){OP_LSR, ADDR_ABSOLUTE_X};
    case 0x66: return (SdnesOpcode){OP_ROR, ADDR_ZERO_PAGE};
    case 0x6a: return (SdnesOpcode){OP_ROR, ADDR_ACCUMULATOR};
    case 0x6e: return (SdnesOpcode){OP_ROR, ADDR_ABSOLUTE};
    case 0x76: return (SdnesOpcode){OP_ROR, ADDR_ZERO_PAGE_X};
    case 0x7e: return (SdnesOpcode){OP_ROR, ADDR_ABSOLUTE_X};
    case 0xc6: return (SdnesOpcode){OP_DEC, ADDR_ZERO_PAGE};
    case 0xce: return (SdnesOpcode){OP_DEC, ADDR_ABSOLUTE};
    case 0xd6: return (SdnesOpcode){OP_DEC, ADDR_ZERO_PAGE_X};
    case 0xde: return (SdnesOpcode){OP_DEC, ADDR_ABSOLUTE_X};
    case 0xe6: return (SdnesOpcode){OP_INC, ADDR_ZERO_PAGE};
    case 0xee: return (SdnesOpcode){OP_INC, ADDR_ABSOLUTE};
    case 0xf6: return (SdnesOpcode){OP_INC, ADDR_ZERO_PAGE_X};
    case 0xfe: return (SdnesOpcode){OP_INC, ADDR_ABSOLUTE_X};
    case 0x84: return (SdnesOpcode){OP_STY, ADDR_ZERO_PAGE};
    case 0x8c: return (SdnesOpcode){OP_STY, ADDR_ABSOLUTE};
    case 0x94: return (SdnesOpcode){OP_STY, ADDR_ZERO_PAGE_X};
    case 0x86: return (SdnesOpcode){OP_STX, ADDR_ZERO_PAGE};
    case 0x8e: return (SdnesOpcode){OP_STX, ADDR_ABSOLUTE};
    case 0x96: return (SdnesOpcode){OP_STX, ADDR_ZERO_PAGE_Y};
    case 0xa0: return (SdnesOpcode){OP_LDY, ADDR_IMMEDIATE};
    case 0xa4: return (SdnesOpcode){OP_LDY, ADDR_ZERO_PAGE};
    case 0xac: return (SdnesOpcode){OP_LDY, ADDR_ABSOLUTE};
    case 0xb4: return (SdnesOpcode){OP_LDY, ADDR_ZERO_PAGE_X};
    case 0xbc: return (SdnesOpcode){OP_LDY, ADDR_ABSOLUTE_X};
    case 0xa2: return (SdnesOpcode){OP_LDX, ADDR_IMMEDIATE};
    case 0xa6: return (SdnesOpcode){OP_LDX, ADDR_ZERO_PAGE};
    case 0xae: return (SdnesOpcode){OP_LDX, ADDR_ABSOLUTE};
    case 0xb6: return (SdnesOpcode){OP_LDX, ADDR_ZERO_PAGE_Y};
    case 0xbe: return (SdnesOpcode){OP_LDX, ADDR_ABSOLUTE_Y};
    case 0xc0: return (SdnesOpcode){OP_CPY, ADDR_IMMEDIATE};
    case 0xc4: return (SdnesOpcode){OP_CPY, ADDR_ZERO_PAGE};
    case 0xcc: return (SdnesOpcode){OP_CPY, ADDR_ABSOLUTE};
    case 0xe0: return (SdnesOpcode){OP_CPX, ADDR_IMMEDIATE};
    case 0xe4: return (SdnesOpcode){OP_CPX, ADDR_ZERO_PAGE};
    case 0xec: return (SdnesOpcode){OP_CPX, ADDR_ABSOLUTE};
    case 0x24: return (SdnesOpcode){OP_BIT, ADDR_ZERO_PAGE};
    case 0x2c: return (SdnesOpcode){OP_BIT, ADDR_ABSOLUTE};
    case 0x10: return (SdnesOpcode){OP_BPL, ADDR_RELATIVE};
    case 0x30: return (SdnesOpcode){OP_BMI, ADDR_RELATIVE};
    case 0x50: return (SdnesOpcode){OP_BVC, ADDR_RELATIVE};
    case 0x70: return (SdnesOpcode){OP_BVS, ADDR_RELATIVE};
    case 0x90: return (SdnesOpcode){OP_BCC, ADDR_RELATIVE};
    case 0xb0: return (SdnesOpcode){OP_BCS, ADDR_RELATIVE};
    case 0xd0: return (SdnesOpcode){OP_BNE, ADDR_RELATIVE};
    case 0xf0: return (SdnesOpcode){OP_BEQ, ADDR_RELATIVE};
    case 0x4c: return (SdnesOpcode){OP_JMP, ADDR_ABSOLUTE};
    case 0x6c: return (SdnesOpcode){OP_JMP, ADDR_INDIRECT};
    case 0x20: return (SdnesOpcode){OP_JSR, ADDR_ABSOLUTE};
    case 0x60: return (SdnesOpcode){OP_RTS, ADDR_IMPLIED};
    case 0x40: return (SdnesOpcode){OP_RTI, ADDR_IMPLIED};
    case 0x00: return (SdnesOpcode){OP_BRK, ADDR_IMPLIED};
    case 0x08: return (SdnesOpcode){OP_PHP, ADDR_IMPLIED};
    case 0x28: return (SdnesOpcode){OP_PLP, ADDR_IMPLIED};
    case 0x48: return (SdnesOpcode){OP_PHA, ADDR_IMPLIED};
    case 0x68: return (SdnesOpcode){OP_PLA, ADDR_IMPLIED};
    case 0x18: return (SdnesOpcode){OP_CLC, ADDR_IMPLIED};
    case 0x38: return (SdnesOpcode){OP_SEC, ADDR_IMPLIED};
    case 0x58: return (SdnesOpcode){OP_CLI, ADDR_IMPLIED};
    case 0x78: return (SdnesOpcode){OP_SEI, ADDR_IMPLIED};
    case 0xb8: return (SdnesOpcode){OP_CLV, ADDR_IMPLIED};
    case 0xd8: return (SdnesOpcode){OP_CLD, ADDR_IMPLIED};
    case 0xf8: return (SdnesOpcode){OP_SED, ADDR_IMPLIED};
    case 0x8a: return (SdnesOpcode){OP_TXA, ADDR_IMPLIED};
    case 0x98: return (SdnesOpcode){OP_TYA, ADDR_IMPLIED};
    case 0x9a: return (SdnesOpcode){OP_TXS, ADDR_IMPLIED};
    case 0xa8: return (SdnesOpcode){OP_TAY, ADDR_IMPLIED};
    case 0xaa: return (SdnesOpcode){OP_TAX, ADDR_IMPLIED};
    case 0xba: return (SdnesOpcode){OP_TSX, ADDR_IMPLIED};
    case 0x88: return (SdnesOpcode){OP_DEY, ADDR_IMPLIED};
    case 0xc8: return (SdnesOpcode){OP_INY, ADDR_IMPLIED};
    case 0xca: return (SdnesOpcode){OP_DEX, ADDR_IMPLIED};
    case 0xe8: return (SdnesOpcode){OP_INX, ADDR_IMPLIED};
    case 0xea: return (SdnesOpcode){OP_NOP, ADDR_IMPLIED};

    /* Irregular undocumented encodings, including the unused STA immediate slot. */
    case 0x02: case 0x12: case 0x22: case 0x32:
    case 0x42: case 0x52: case 0x62: case 0x72:
    case 0x92: case 0xb2: case 0xd2: case 0xf2:
        return (SdnesOpcode){OP_JAM, ADDR_IMPLIED};
    case 0x1a: case 0x3a: case 0x5a: case 0x7a:
    case 0xda: case 0xfa:
        return (SdnesOpcode){OP_NOP, ADDR_IMPLIED};
    case 0x80: case 0x82: case 0x89: case 0xc2:
    case 0xe2:
        return (SdnesOpcode){OP_NOP, ADDR_IMMEDIATE};
    case 0x04: case 0x44: case 0x64:
        return (SdnesOpcode){OP_NOP, ADDR_ZERO_PAGE};
    case 0x14: case 0x34: case 0x54: case 0x74:
    case 0xd4: case 0xf4:
        return (SdnesOpcode){OP_NOP, ADDR_ZERO_PAGE_X};
    case 0x0c: return (SdnesOpcode){OP_NOP, ADDR_ABSOLUTE};
    case 0x1c: case 0x3c: case 0x5c: case 0x7c:
    case 0xdc: case 0xfc:
        return (SdnesOpcode){OP_NOP, ADDR_ABSOLUTE_X};
    case 0x0b: case 0x2b:
        return (SdnesOpcode){OP_ANC, ADDR_IMMEDIATE};
    case 0x4b: return (SdnesOpcode){OP_ALR, ADDR_IMMEDIATE};
    case 0x6b: return (SdnesOpcode){OP_ARR, ADDR_IMMEDIATE};
    case 0x8b: return (SdnesOpcode){OP_ANE, ADDR_IMMEDIATE};
    case 0xab: return (SdnesOpcode){OP_LXA, ADDR_IMMEDIATE};
    case 0xcb: return (SdnesOpcode){OP_AXS, ADDR_IMMEDIATE};
    case 0xeb: return (SdnesOpcode){OP_SBC, ADDR_IMMEDIATE};
    case 0x93: return (SdnesOpcode){OP_AHX, ADDR_INDIRECT_INDEXED_Y};
    case 0x9f: return (SdnesOpcode){OP_AHX, ADDR_ABSOLUTE_Y};
    case 0x9b: return (SdnesOpcode){OP_TAS, ADDR_ABSOLUTE_Y};
    case 0x9c: return (SdnesOpcode){OP_SHY, ADDR_ABSOLUTE_X};
    case 0x9e: return (SdnesOpcode){OP_SHX, ADDR_ABSOLUTE_Y};
    case 0x97: return (SdnesOpcode){OP_SAX, ADDR_ZERO_PAGE_Y};
    case 0xb7: return (SdnesOpcode){OP_LAX, ADDR_ZERO_PAGE_Y};
    case 0xbb: return (SdnesOpcode){OP_LAS, ADDR_ABSOLUTE_Y};
    case 0xbf: return (SdnesOpcode){OP_LAX, ADDR_ABSOLUTE_Y};
    default:
        /* All remaining opcodes belong to cc=11. */
        if ((opcode & 3u) != 3u || address_column == 2u)
            abort();
        return (SdnesOpcode){group_three[operation_row], group_addressing[address_column]};
    }
}
