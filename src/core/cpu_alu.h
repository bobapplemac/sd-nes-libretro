#ifndef SDNES_CPU_ALU_H
#define SDNES_CPU_ALU_H

#include "cpu.h"

void sdnes_cpu_set_flag(SdnesCpu *cpu, uint8_t flag, bool set);
uint8_t sdnes_cpu_set_nz(SdnesCpu *cpu, uint8_t value);
void sdnes_cpu_apply_operand(SdnesCpu *cpu, uint8_t operand);
uint8_t sdnes_cpu_modify_operand(SdnesCpu *cpu, uint8_t operand);

#endif
