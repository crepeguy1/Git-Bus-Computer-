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
    uint8_t disk[1024] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0x0000;
    memory[0] = 0xB8; memory[1] = 0xFF; memory[2] = 0xFF; /* MOV AX, 0xFFFF */
    memory[3] = 0x05; memory[4] = 0x01; memory[5] = 0x00; /* ADD AX, 1 */
    memory[6] = 0x2D; memory[7] = 0x01; memory[8] = 0x00; /* SUB AX, 1 */
    memory[9] = 0xF4;                                       /* HLT */

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_ZERO)) ==
           (X86_FLAG_CARRY | X86_FLAG_ZERO));
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF);
    assert((cpu.flags & X86_FLAG_CARRY) != 0);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_HALTED);
    assert(cpu.cycles == 4);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 0);
}

static void test_relative_jump_and_unsupported_opcode(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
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
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 5);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x5678);

    memory[cpu.ip] = 0x0F;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported opcode 0x0F") != NULL);
}

static void test_bios_reads_floppy_sector_to_es_bx(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[2 * X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ax = 0x0201;
    cpu.cx = 0x0002;
    cpu.dx = 0;
    cpu.es = 0;
    cpu.bx = 0x7E00;
    memory[0] = 0xCD;
    memory[1] = 0x13;
    for (uint16_t i = 0; i < X86_SECTOR_SIZE; ++i) {
        disk[X86_SECTOR_SIZE + i] = (uint8_t)i;
    }

    assert(x86_step(
        &cpu, memory, disk, sizeof(disk), trace, sizeof(trace)
    ) == 1);
    assert(memcmp(memory + 0x7E00, disk + X86_SECTOR_SIZE, X86_SECTOR_SIZE) == 0);
    assert((cpu.flags & X86_FLAG_CARRY) == 0);
    assert((cpu.ax & 0xFF00) == 0);
    assert((cpu.ax & 0x00FF) == 1);
    assert(strstr(trace, "read 1 sector") != NULL);
}

static void test_bios_reports_invalid_sector(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[2 * X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ax = 0x0201;
    cpu.cx = 0x0013;
    memory[0] = 0xCD;
    memory[1] = 0x13;

    assert(x86_step(
        &cpu, memory, disk, sizeof(disk), trace, sizeof(trace)
    ) == 1);
    assert((cpu.flags & X86_FLAG_CARRY) != 0);
    assert((cpu.ax >> 8) == 0x04);
    assert(strstr(trace, "read failed") != NULL);
}

static void test_bios_requests_git_backed_hard_disk_read(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t floppy[X86_SECTOR_SIZE] = {0};
    uint8_t state[X86_CPU_STATE_SIZE];
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ax = 0x0201;
    cpu.cx = 0x0002;
    cpu.dx = 0x0080;
    cpu.es = 0;
    cpu.bx = 0x8000;
    memory[0] = 0xCD;
    memory[1] = 0x13;

    assert(x86_step(
        &cpu, memory, floppy, sizeof(floppy), trace, sizeof(trace)
    ) == 1);
    assert(cpu.status == X86_STATUS_DISK_REQUEST);
    assert(cpu.ip == 2);
    assert(cpu.cycles == 1);
    assert(strstr(trace, "hard disk read pending from CHS 0/0/2") != NULL);

    x86_cpu_encode(&cpu, state);
    assert(x86_cpu_decode(&cpu, state, sizeof(state)) == 1);
    assert(cpu.status == X86_STATUS_DISK_REQUEST);
}

int main(void) {
    test_reset_vector();
    test_move_add_subtract_and_halt();
    test_relative_jump_and_unsupported_opcode();
    test_bios_reads_floppy_sector_to_es_bx();
    test_bios_reports_invalid_sector();
    test_bios_requests_git_backed_hard_disk_read();
    puts("x86 CPU tests passed");
    return 0;
}
