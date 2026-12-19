#include "../pc/x86_cpu.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint16_t test_read_u16_le(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

static void install_bios_disk_handler(uint8_t *memory) {
    memory[0x13 * 4] = 0x00;
    memory[0x13 * 4 + 1] = 0x01;
    memory[0x13 * 4 + 2] = 0x00;
    memory[0x13 * 4 + 3] = 0xF0;
    memory[0xF0100] = 0xCD;
    memory[0xF0101] = X86_BIOS_DISK_VECTOR;
    memory[0xF0102] = 0xCF;
}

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

static void test_inc_dec_and_loop_control_flow(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t arithmetic_flags =
        X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
        X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ax = 0xFFFF;
    cpu.bx = 0x8000;
    cpu.flags |= X86_FLAG_CARRY;
    memory[0] = 0x40;
    memory[1] = 0x4B;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0 && (cpu.flags & X86_FLAG_CARRY) != 0);
    assert((cpu.flags & arithmetic_flags) ==
           (X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX | X86_FLAG_ZERO));
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0x7FFF && (cpu.flags & X86_FLAG_CARRY) != 0);
    assert((cpu.flags & X86_FLAG_OVERFLOW) != 0);

    cpu.ip = 10;
    cpu.cx = 2;
    cpu.flags &= (uint16_t)~X86_FLAG_ZERO;
    memory[10] = 0xE2; memory[11] = 0xFE;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.ip == 10);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0 && cpu.ip == 12);

    cpu.ip = 20;
    cpu.cx = 2;
    cpu.flags &= (uint16_t)~X86_FLAG_ZERO;
    memory[20] = 0xE0; memory[21] = 0xFE;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.ip == 20);
    cpu.flags |= X86_FLAG_ZERO;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0 && cpu.ip == 22);

    cpu.ip = 25;
    cpu.cx = 2;
    cpu.flags |= X86_FLAG_ZERO;
    memory[25] = 0xE1; memory[26] = 0xFE;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.ip == 25 && (cpu.flags & X86_FLAG_ZERO) != 0);
    cpu.flags &= (uint16_t)~X86_FLAG_ZERO;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0 && cpu.ip == 27 && (cpu.flags & X86_FLAG_ZERO) == 0);

    cpu.ip = 30;
    cpu.cx = 1;
    cpu.flags |= X86_FLAG_ZERO;
    memory[30] = 0xE1; memory[31] = 0xFE;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0 && cpu.ip == 32);

    cpu.ip = 40;
    cpu.cx = 0;
    memory[40] = 0xE3; memory[41] = 0x02;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0 && cpu.ip == 44);
    cpu.ip = 40;
    cpu.cx = 1;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.ip == 42);
    assert((cpu.flags & X86_FLAG_ZERO) != 0);
}

static void test_bios_reads_floppy_sector_to_es_bx(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[2 * X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.sp = 0x9000;
    cpu.ax = 0x0201;
    cpu.cx = 0x0002;
    cpu.dx = 0;
    cpu.es = 0;
    cpu.bx = 0x7E00;
    memory[0] = 0xCD;
    memory[1] = 0x13;
    install_bios_disk_handler(memory);
    for (uint16_t i = 0; i < X86_SECTOR_SIZE; ++i) {
        disk[X86_SECTOR_SIZE + i] = (uint8_t)i;
    }

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cs == 0xF000 && cpu.ip == 0x0100);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memcmp(memory + 0x7E00, disk + X86_SECTOR_SIZE, X86_SECTOR_SIZE) == 0);
    assert((cpu.flags & X86_FLAG_CARRY) == 0);
    assert(strstr(trace, "read 1 sector") != NULL);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cs == 0 && cpu.ip == 2 && cpu.sp == 0x9000);
    assert((cpu.flags & X86_FLAG_CARRY) == 0);
    assert((cpu.ax & 0xFF00) == 0);
    assert((cpu.ax & 0x00FF) == 1);
}

static void test_bios_reports_invalid_sector(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[2 * X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.sp = 0x9000;
    cpu.ax = 0x0201;
    cpu.cx = 0x0013;
    memory[0] = 0xCD;
    memory[1] = 0x13;
    install_bios_disk_handler(memory);

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(strstr(trace, "read failed") != NULL);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.flags & X86_FLAG_CARRY) != 0);
    assert((cpu.ax >> 8) == 0x04);
}

static void test_bios_requests_git_backed_hard_disk_read(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t floppy[X86_SECTOR_SIZE] = {0};
    uint8_t state[X86_CPU_STATE_SIZE];
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.sp = 0x9000;
    cpu.ax = 0x0201;
    cpu.cx = 0x0002;
    cpu.dx = 0x0080;
    cpu.es = 0;
    cpu.bx = 0x8000;
    memory[0] = 0xCD;
    memory[1] = 0x13;
    install_bios_disk_handler(memory);

    assert(x86_step(&cpu, memory, floppy, sizeof(floppy), trace, sizeof(trace)) == 1);
    assert(cpu.cs == 0xF000 && cpu.ip == 0x0100);
    assert(x86_step(&cpu, memory, floppy, sizeof(floppy), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_DISK_REQUEST);
    assert(cpu.ip == 0x0102);
    assert(cpu.cycles == 2);
    assert(strstr(trace, "hard disk read pending from CHS 0/0/2") != NULL);

    x86_cpu_encode(&cpu, state);
    assert(x86_cpu_decode(&cpu, state, sizeof(state)) == 1);
    assert(cpu.status == X86_STATUS_DISK_REQUEST);
}

static void test_generic_interrupt_iret_and_flags_stack(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint32_t program_address = 0x10000;
    const uint32_t handler_address = 0x33456;

    x86_cpu_reset(&cpu);
    cpu.cs = 0x1000;
    cpu.ss = 0x2000;
    cpu.sp = 0x1000;
    cpu.flags = 0x0203;
    memory[program_address] = 0xCD;
    memory[program_address + 1] = 0x20;
    memory[program_address + 2] = 0x9C;
    memory[program_address + 3] = 0x9D;
    memory[0x20 * 4] = 0x56;
    memory[0x20 * 4 + 1] = 0x34;
    memory[0x20 * 4 + 2] = 0x00;
    memory[0x20 * 4 + 3] = 0x30;
    memory[handler_address] = 0xCF;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cs == 0x3000 && cpu.ip == 0x3456);
    assert(cpu.sp == 0x0FFA);
    assert((cpu.flags & X86_FLAG_INTERRUPT) == 0);
    assert(test_read_u16_le(memory + 0x20FFA) == 2);
    assert(test_read_u16_le(memory + 0x20FFC) == 0x1000);
    assert(test_read_u16_le(memory + 0x20FFE) == 0x0203);

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cs == 0x1000 && cpu.ip == 2);
    assert(cpu.sp == 0x1000 && cpu.flags == 0x0203);

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    cpu.flags = 0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.flags == 0x0203 && cpu.sp == 0x1000);
}

static void test_modrm_register_and_memory_moves(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1000;
    cpu.ss = 0x2000;
    cpu.bx = 0x0100;
    cpu.bp = 0x0100;
    cpu.si = 0x0020;
    cpu.ax = 0xBEEF;
    memory[0] = 0x89; memory[1] = 0x40; memory[2] = 0xFE;
    memory[3] = 0x8B; memory[4] = 0x56; memory[5] = 0x04;
    memory[6] = 0x89; memory[7] = 0x06; memory[8] = 0x34; memory[9] = 0x12;
    memory[10] = 0xC7; memory[11] = 0x07; memory[12] = 0x78; memory[13] = 0x56;
    memory[14] = 0x8B; memory[15] = 0xD8;
    memory[16] = 0x8D; memory[17] = 0x57; memory[18] = 0x04;
    memory[19] = 0x8B; memory[20] = 0x84; memory[21] = 0x10; memory[22] = 0x00;
    memory[0x20104] = 0x34;
    memory[0x20105] = 0x12;
    memory[0x10030] = 0xFE;
    memory[0x10031] = 0xCA;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(test_read_u16_le(memory + 0x1011E) == 0xBEEF);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.dx == 0x1234);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(test_read_u16_le(memory + 0x11234) == 0xBEEF);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(test_read_u16_le(memory + 0x10100) == 0x5678);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0xBEEF);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.dx == 0xBEF3);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xCAFE);
}

static void test_stack_calls_and_returns(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ss = 0x3000;
    cpu.sp = 0x1000;
    cpu.ax = 0xAABB;
    memory[0] = 0x68; memory[1] = 0x34; memory[2] = 0x12;
    memory[3] = 0x5B;
    memory[4] = 0x6A; memory[5] = 0xF0;
    memory[6] = 0x58;
    memory[7] = 0x50;
    memory[8] = 0x5F;
    memory[9] = 0xE8; memory[10] = 0x02; memory[11] = 0x00;
    memory[12] = 0xF4;
    memory[13] = 0x90;
    memory[14] = 0xC3;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.sp == 0x0FFE);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0x1234 && cpu.sp == 0x1000);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.sp == 0x0FFE);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFF0 && cpu.sp == 0x1000);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.sp == 0x0FFE);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.di == 0xFFF0 && cpu.sp == 0x1000);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 14 && cpu.sp == 0x0FFE);
    assert(test_read_u16_le(memory + 0x30FFE) == 12);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 12 && cpu.sp == 0x1000);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_HALTED);

    cpu.status = X86_STATUS_RUNNING;
    cpu.ip = 15;
    memory[15] = 0xB8; memory[16] = 0x30; memory[17] = 0x00;
    memory[18] = 0xFF; memory[19] = 0xD0;
    memory[20] = 0xFF; memory[21] = 0xF0;
    memory[22] = 0x8F; memory[23] = 0xC3;
    memory[0x30] = 0xC3;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 0x30 && cpu.sp == 0x0FFE);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 20 && cpu.sp == 0x1000);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.sp == 0x0FFE);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0x0030 && cpu.sp == 0x1000);

    cpu.ip = 24;
    cpu.sp = 0x0FF0;
    memory[24] = 0xC2; memory[25] = 0x04; memory[26] = 0x00;
    memory[0x30FF0] = 0x34;
    memory[0x30FF1] = 0x12;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 0x1234 && cpu.sp == 0x0FF6);
}

static void test_modrm_alu_results_and_flags(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint16_t arithmetic_flags =
        X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
        X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1000;
    memory[0] = 0x03; memory[1] = 0xC3;
    memory[2] = 0x2B; memory[3] = 0x06; memory[4] = 0x00; memory[5] = 0x20;
    memory[6] = 0x39; memory[7] = 0x0E; memory[8] = 0x02; memory[9] = 0x20;
    memory[10] = 0x85; memory[11] = 0xC3;
    memory[12] = 0x0B; memory[13] = 0xC3;
    memory[14] = 0x23; memory[15] = 0xC3;
    memory[16] = 0x33; memory[17] = 0xC0;
    memory[18] = 0x09; memory[19] = 0x0E; memory[20] = 0x00; memory[21] = 0x20;
    memory[22] = 0x83; memory[23] = 0xC0; memory[24] = 0xFF;
    memory[25] = 0x81; memory[26] = 0xE8; memory[27] = 0x01; memory[28] = 0x00;
    memory[29] = 0x81; memory[30] = 0xF8; memory[31] = 0x01; memory[32] = 0x00;

    cpu.ax = 0x7FFF;
    cpu.bx = 0x0001;
    cpu.flags = (uint16_t)(X86_FLAG_INTERRUPT | X86_FLAG_DIRECTION | X86_FLAG_CARRY);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x8000);
    assert((cpu.flags & arithmetic_flags) ==
           (X86_FLAG_PARITY | X86_FLAG_AUX | X86_FLAG_SIGN | X86_FLAG_OVERFLOW));
    assert((cpu.flags & (X86_FLAG_INTERRUPT | X86_FLAG_DIRECTION)) ==
           (X86_FLAG_INTERRUPT | X86_FLAG_DIRECTION));

    cpu.ip = 2;
    cpu.ax = 0x8000;
    memory[0x12000] = 0xFF;
    memory[0x12001] = 0x7F;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 1);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_AUX | X86_FLAG_OVERFLOW));

    cpu.ip = 6;
    cpu.cx = 0x1234;
    memory[0x12002] = 0x34;
    memory[0x12003] = 0x12;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0x1234);
    assert(test_read_u16_le(memory + 0x12002) == 0x1234);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));

    cpu.ip = 10;
    cpu.ax = 0x0F0F;
    cpu.bx = 0x00F0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x0F0F && cpu.bx == 0x00F0);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));

    cpu.ip = 12;
    cpu.ax = 0x8000;
    cpu.bx = 0x0001;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x8001);
    assert((cpu.flags & arithmetic_flags) == X86_FLAG_SIGN);

    cpu.ip = 14;
    cpu.ax = 0xF0F0;
    cpu.bx = 0x0F0F;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));

    cpu.ip = 16;
    cpu.ax = 0xABCD;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));

    cpu.ip = 18;
    cpu.cx = 0x0001;
    memory[0x12000] = 0x00;
    memory[0x12001] = 0x80;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(test_read_u16_le(memory + 0x12000) == 0x8001);
    assert((cpu.flags & arithmetic_flags) == X86_FLAG_SIGN);

    cpu.ip = 22;
    cpu.ax = 0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF);
    assert((cpu.flags & arithmetic_flags) ==
           (X86_FLAG_PARITY | X86_FLAG_SIGN));

    cpu.ip = 25;
    cpu.ax = 2;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 1);
    assert((cpu.flags & arithmetic_flags) == 0);

    cpu.ip = 29;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 1);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));
}

static void test_byte_register_memory_moves_and_alu(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint16_t arithmetic_flags =
        X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
        X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1000;
    cpu.bx = 0x0100;
    cpu.ax = 0x12AB;
    cpu.cx = 0x0001;
    memory[0] = 0xB4; memory[1] = 0xFF;
    memory[2] = 0x88; memory[3] = 0x27;
    memory[4] = 0x8A; memory[5] = 0x07;
    memory[6] = 0xC6; memory[7] = 0x07; memory[8] = 0x55;
    memory[9] = 0x8A; memory[10] = 0x07;
    memory[11] = 0x04; memory[12] = 0x01;
    memory[13] = 0x00; memory[14] = 0x0F;
    memory[15] = 0x2A; memory[16] = 0x07;
    memory[17] = 0x3A; memory[18] = 0x07;
    memory[19] = 0x32; memory[20] = 0xC0;
    memory[0x10100] = 0x00;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFAB);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x10100] == 0xFF);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x10100] == 0x55);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFF55);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFF56);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x10100] == 0x56);
    assert((cpu.flags & arithmetic_flags) == X86_FLAG_PARITY);

    cpu.ip = 15;
    cpu.ax = 0xFF00;
    memory[0x10100] = 0x01;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.ax & 0x00FF) == 0xFF);
    assert((cpu.flags & arithmetic_flags) ==
           (X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX | X86_FLAG_SIGN));

    cpu.ip = 17;
    cpu.ax = 0xFF01;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFF01);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));

    cpu.ip = 19;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFF00);
    assert((cpu.flags & arithmetic_flags) == (X86_FLAG_PARITY | X86_FLAG_ZERO));
}

static void test_segment_overrides_select_memory_segment(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0x3000;
    cpu.ds = 0x1000;
    cpu.ss = 0x2000;
    cpu.es = 0x4000;
    cpu.bx = 0x0100;
    memory[0x30000] = 0x26; memory[0x30001] = 0x8A; memory[0x30002] = 0x07;
    memory[0x30003] = 0x2E; memory[0x30004] = 0x8A; memory[0x30005] = 0x07;
    memory[0x30006] = 0x36; memory[0x30007] = 0x8A; memory[0x30008] = 0x07;
    memory[0x30009] = 0x3E; memory[0x3000A] = 0x8A; memory[0x3000B] = 0x07;
    memory[0x3000C] = 0x8A; memory[0x3000D] = 0x07;
    memory[0x3000E] = 0x2E; memory[0x3000F] = 0x8B; memory[0x30010] = 0x07;
    memory[0x10100] = 0xD1;
    memory[0x20100] = 0xA5;
    memory[0x30100] = 0xC3;
    memory[0x30101] = 0x12;
    memory[0x30102] = 0x34;
    memory[0x40100] = 0xE4;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((uint8_t)cpu.ax == 0xE4);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((uint8_t)cpu.ax == 0xC3);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((uint8_t)cpu.ax == 0xA5);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((uint8_t)cpu.ax == 0xD1);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((uint8_t)cpu.ax == 0xD1);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x12C3);
}

static void test_string_instructions_and_repeat_prefixes(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1000;
    cpu.es = 0x2000;
    cpu.si = 0x0100;
    cpu.di = 0x0200;
    memory[0] = 0xA4;
    memory[1] = 0xA5;
    memory[2] = 0xAA;
    memory[3] = 0xAB;
    memory[4] = 0xAC;
    memory[5] = 0xAD;
    memory[6] = 0xA6;
    memory[7] = 0xA7;
    memory[8] = 0xAE;
    memory[9] = 0xAF;
    memory[10] = 0xF3; memory[11] = 0xA4;
    memory[12] = 0xF3; memory[13] = 0xA6;
    memory[14] = 0xF2; memory[15] = 0xAE;
    memory[16] = 0xF3; memory[17] = 0xA4;
    memory[18] = 0xA4;
    memory[20] = 0x2E; memory[21] = 0xA4;

    memory[0x10100] = 0x12;
    memory[0x10101] = 0x56; memory[0x10102] = 0x34;
    memory[0x10103] = 0x90;
    memory[0x10104] = 0x9A; memory[0x10105] = 0x78;
    memory[0x10106] = 0x55;
    memory[0x10107] = 0x34; memory[0x10108] = 0x12;
    memory[0x20206] = 0x55;
    memory[0x20207] = 0x34; memory[0x20208] = 0x12;
    memory[0x20209] = 0x9A;
    memory[0x2020A] = 0x9A; memory[0x2020B] = 0x78;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x20200] == 0x12 && cpu.si == 0x0101 && cpu.di == 0x0201);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(test_read_u16_le(memory + 0x20201) == 0x3456);
    assert(cpu.si == 0x0103 && cpu.di == 0x0203);

    cpu.ax = 0xCA7E;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x20203] == 0x7E && cpu.di == 0x0204);
    cpu.ax = 0xCAFE;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(test_read_u16_le(memory + 0x20204) == 0xCAFE && cpu.di == 0x0206);

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((uint8_t)cpu.ax == 0x90 && cpu.si == 0x0104);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x789A && cpu.si == 0x0106);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.flags & X86_FLAG_ZERO) != 0 && cpu.si == 0x0107 && cpu.di == 0x0207);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.flags & X86_FLAG_ZERO) != 0 && cpu.si == 0x0109 && cpu.di == 0x0209);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.flags & X86_FLAG_ZERO) != 0 && cpu.di == 0x020A);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.flags & X86_FLAG_ZERO) != 0 && cpu.di == 0x020C);

    cpu.si = 0x0300;
    cpu.di = 0x0400;
    cpu.cx = 3;
    memory[0x10300] = 0x11; memory[0x10301] = 0x22; memory[0x10302] = 0x33;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 2 && cpu.si == 0x0301 && cpu.di == 0x0401 && cpu.ip == 10);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.si == 0x0302 && cpu.di == 0x0402 && cpu.ip == 10);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0 && cpu.si == 0x0303 && cpu.di == 0x0403 && cpu.ip == 12);
    assert(memory[0x20400] == 0x11 && memory[0x20401] == 0x22 && memory[0x20402] == 0x33);

    cpu.si = 0x0500;
    cpu.di = 0x0600;
    cpu.cx = 3;
    memory[0x10500] = 1; memory[0x10501] = 2; memory[0x10502] = 3;
    memory[0x20600] = 1; memory[0x20601] = 9; memory[0x20602] = 3;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 2 && cpu.ip == 12 && (cpu.flags & X86_FLAG_ZERO) != 0);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.ip == 14 && (cpu.flags & X86_FLAG_ZERO) == 0);

    cpu.ax = 0x0055;
    cpu.di = 0x0700;
    cpu.cx = 3;
    memory[0x20700] = 1; memory[0x20701] = 0x55; memory[0x20702] = 2;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 2 && cpu.ip == 14 && (cpu.flags & X86_FLAG_ZERO) == 0);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 1 && cpu.ip == 16 && (cpu.flags & X86_FLAG_ZERO) != 0);

    cpu.si = 0x0777;
    cpu.di = 0x0888;
    cpu.cx = 0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.si == 0x0777 && cpu.di == 0x0888 && cpu.cx == 0 && cpu.ip == 18);

    cpu.flags |= X86_FLAG_DIRECTION;
    cpu.si = 0x0811;
    cpu.di = 0x0911;
    memory[0x10811] = 0xAA;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x20911] == 0xAA && cpu.si == 0x0810 && cpu.di == 0x0910);

    cpu.flags &= (uint16_t)~X86_FLAG_DIRECTION;
    cpu.ip = 20;
    cpu.si = 0x0A00;
    cpu.di = 0x0B00;
    memory[0x00A00] = 0xC3;
    memory[0x10A00] = 0xD3;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x20B00] == 0xC3 && cpu.si == 0x0A01 && cpu.di == 0x0B01);
}

int main(void) {
    test_reset_vector();
    test_move_add_subtract_and_halt();
    test_relative_jump_and_unsupported_opcode();
    test_inc_dec_and_loop_control_flow();
    test_bios_reads_floppy_sector_to_es_bx();
    test_bios_reports_invalid_sector();
    test_bios_requests_git_backed_hard_disk_read();
    test_generic_interrupt_iret_and_flags_stack();
    test_modrm_register_and_memory_moves();
    test_stack_calls_and_returns();
    test_modrm_alu_results_and_flags();
    test_byte_register_memory_moves_and_alu();
    test_segment_overrides_select_memory_segment();
    test_string_instructions_and_repeat_prefixes();
    puts("x86 CPU tests passed");
    return 0;
}
