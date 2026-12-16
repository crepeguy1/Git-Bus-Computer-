#include "../pc/x86_cpu.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_reset_vector(void) {
    X86Cpu cpu;
    x86_cpu_reset(&cpu);
    assert(cpu.cs == 0xFFFF);
    assert(cpu.ip == 0x0000);
    assert(cpu.flags == 0x0002);
    assert(cpu.status == X86_STATUS_RUNNING);
    assert(x86_physical_address(cpu.cs, cpu.ip) == 0xFFFF0);
}

static void test_move_add_subtract_and_halt(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0x0000;
    memory[0] = 0xB8; memory[1] = 0xFF; memory[2] = 0xFF; /* MOV AX, 0xFFFF */
    memory[3] = 0x05; memory[4] = 0x01; memory[5] = 0x00; /* ADD AX, 1 */
    memory[6] = 0x2D; memory[7] = 0x01; memory[8] = 0x00; /* SUB AX, 1 */
    memory[9] = 0xF4;                                       /* HLT */

    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF);
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_ZERO)) ==
           (X86_FLAG_CARRY | X86_FLAG_ZERO));
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF);
    assert((cpu.flags & X86_FLAG_CARRY) != 0);
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_HALTED);
    assert(cpu.cycles == 4);
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 0);
}

static void test_relative_jump_and_unsupported_opcode(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    memory[0] = 0xEB;
    memory[1] = 0x03;
    memory[2] = 0xB8;
    memory[3] = 0x34;
    memory[4] = 0x12;
    memory[5] = 0xB8;
    memory[6] = 0x78;
    memory[7] = 0x56;
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.ip == 5);
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x5678);

    memory[cpu.ip] = 0x0F;
    assert(x86_step(&cpu, memory, trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported opcode 0x0F") != NULL);
}

int main(void) {
    test_reset_vector();
    test_move_add_subtract_and_halt();
    test_relative_jump_and_unsupported_opcode();
    puts("x86 CPU tests passed");
    return 0;
}
