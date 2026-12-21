/* Real-mode instruction and BIOS-service regression tests for the x86 core. */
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

static void install_bios_video_handler(uint8_t *memory) {
    memory[0x10 * 4] = 0x20;
    memory[0x10 * 4 + 1] = 0x01;
    memory[0x10 * 4 + 2] = 0x00;
    memory[0x10 * 4 + 3] = 0xF0;
    memory[0xF0120] = 0xCD;
    memory[0xF0121] = X86_BIOS_VIDEO_VECTOR;
    memory[0xF0122] = 0xCF;
}

static void call_bios_teletype(
    X86Cpu *cpu,
    uint8_t *memory,
    const uint8_t *disk,
    uint8_t character,
    char *trace,
    uint32_t trace_cap
) {
    cpu->ip = 0;
    cpu->ax = (uint16_t)(0x0E00 | character);
    for (uint8_t step = 0; step < 3; ++step) {
        assert(x86_step(cpu, memory, disk, X86_SECTOR_SIZE,
                        trace, trace_cap) == 1);
    }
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

static void test_cmp_ax_immediate_word(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ax = 0x1234;
    memory[0] = 0x3D; memory[1] = 0x35; memory[2] = 0x12;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x1234);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_ZERO | X86_FLAG_SIGN)) ==
           (X86_FLAG_CARRY | X86_FLAG_SIGN));
    assert(strcmp(trace, "CMP AX, 0x1235") == 0);

    cpu.ip = 0;
    memory[1] = 0x34;
    cpu.flags = X86_FLAG_CARRY | X86_FLAG_ZERO;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x1234);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_ZERO)) == X86_FLAG_ZERO);
}

static void test_xchg_ax_with_general_registers(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint16_t flags = X86_FLAG_CARRY | X86_FLAG_ZERO | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    memory[0] = 0x91; /* XCHG AX, CX */
    memory[1] = 0x96; /* XCHG AX, SI */
    cpu.ax = 0x1234;
    cpu.cx = 0xABCD;
    cpu.si = 0x5678;
    cpu.flags |= flags;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xABCD && cpu.cx == 0x1234);
    assert(cpu.flags == (uint16_t)(0x0002 | flags));
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x5678 && cpu.si == 0xABCD);
    assert(cpu.flags == (uint16_t)(0x0002 | flags));
}

static void test_xchg_byte_register_and_memory_operands(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint16_t flags = X86_FLAG_CARRY | X86_FLAG_ZERO | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0;
    memory[0] = 0x86; memory[1] = 0xC3; /* XCHG AL, BL */
    memory[2] = 0x86; memory[3] = 0x0E; /* XCHG CL, [0x0100] */
    memory[4] = 0x00; memory[5] = 0x01;
    memory[6] = 0x86; memory[7] = 0xC0; /* XCHG AL, AL */
    cpu.ax = 0xAB12;
    cpu.bx = 0x0034;
    cpu.cx = 0x005A;
    memory[0x0100] = 0xA5;
    cpu.flags |= flags;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.ax & 0x00FF) == 0x34 && (cpu.bx & 0x00FF) == 0x12);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.cx & 0x00FF) == 0xA5 && memory[0x0100] == 0x5A);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.ax & 0x00FF) == 0x34);
    assert(cpu.flags == (uint16_t)(0x0002 | flags));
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

static void test_cli_sti_toggle_interrupt_flag(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t preserved_flags =
        X86_FLAG_CARRY | X86_FLAG_ZERO |
        X86_FLAG_DIRECTION | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.flags |= X86_FLAG_INTERRUPT | preserved_flags;
    memory[0] = 0xFA;
    memory[1] = 0xFB;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "CLI") == 0);
    assert((cpu.flags & (X86_FLAG_INTERRUPT | preserved_flags)) == preserved_flags);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "STI") == 0);
    assert((cpu.flags & (X86_FLAG_INTERRUPT | preserved_flags)) ==
           (X86_FLAG_INTERRUPT | preserved_flags));
}

static void test_cld_std_toggle_direction_flag(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_CARRY | X86_FLAG_ZERO;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.flags |= X86_FLAG_DIRECTION | preserved_flags;
    memory[0] = 0xFC;
    memory[1] = 0xFD;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "CLD") == 0);
    assert((cpu.flags & (X86_FLAG_DIRECTION | preserved_flags)) == preserved_flags);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "STD") == 0);
    assert((cpu.flags & (X86_FLAG_DIRECTION | preserved_flags)) ==
           (X86_FLAG_DIRECTION | preserved_flags));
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

static void test_bios_teletype_writes_text_video_memory(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ss = 0;
    cpu.sp = 0x9000;
    cpu.flags = X86_FLAG_INTERRUPT | 0x0002;
    memory[0] = 0xCD;
    memory[1] = 0x10;
    install_bios_video_handler(memory);

    call_bios_teletype(&cpu, memory, disk, 'A', trace, sizeof(trace));
    assert(cpu.cs == 0 && cpu.sp == 0x9000);
    assert(memory[0xB8000] == 'A' && memory[0xB8001] == 0x07);
    assert(memory[0x450] == 1 && memory[0x451] == 0);
    assert((cpu.flags & X86_FLAG_INTERRUPT) != 0);

    call_bios_teletype(&cpu, memory, disk, '\n', trace, sizeof(trace));
    assert(memory[0x450] == 1 && memory[0x451] == 1);
    call_bios_teletype(&cpu, memory, disk, '\r', trace, sizeof(trace));
    assert(memory[0x450] == 0 && memory[0x451] == 1);
    call_bios_teletype(&cpu, memory, disk, 'B', trace, sizeof(trace));
    assert(memory[0xB80A0] == 'B' && memory[0xB80A1] == 0x07);

    memory[0xB8000] = 'Q';
    memory[0xB8001] = 0x07;
    memory[0x450] = 79;
    memory[0x451] = 24;
    call_bios_teletype(&cpu, memory, disk, 'Z', trace, sizeof(trace));
    assert(memory[0xB8000] == 'B');
    assert(memory[0xB8EFE] == 'Z');
    assert(memory[0xB8EFF] == 0x07);
    assert(memory[0xB8F00] == ' ' && memory[0xB8F01] == 0x07);
    assert(memory[0x450] == 0 && memory[0x451] == 24);

    cpu.ip = 0;
    cpu.ax = 0x0200;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported BIOS INT 10h function") != NULL);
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

static void test_move_segment_register_to_register_and_memory(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1234;
    memory[0] = 0x8C; memory[1] = 0xD8; /* MOV AX, DS */
    memory[2] = 0x8C; memory[3] = 0x1E; /* MOV [0x0100], DS */
    memory[4] = 0x00; memory[5] = 0x01;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x1234);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    uint32_t destination = x86_physical_address(cpu.ds, 0x0100);
    assert(memory[destination] == 0x34 && memory[destination + 1] == 0x12);

    cpu.ip = 6;
    memory[6] = 0x8C; memory[7] = 0xF0; /* Invalid segment-register index */
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported MOV segment-register operand") != NULL);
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

static void test_far_indirect_jump_from_memory(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    uint16_t pointer_offset;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ss = 0x1000;
    cpu.sp = 0x9000;
    cpu.bp = 0x0100;
    memory[0] = 0xFF; memory[1] = 0x6E; memory[2] = 0x5A; /* JMP far [BP+0x5A] */
    pointer_offset = (uint16_t)(cpu.bp + 0x5A);
    uint32_t pointer_address = x86_physical_address(cpu.ss, pointer_offset);
    memory[pointer_address] = 0x34;
    memory[pointer_address + 1] = 0x12;
    memory[pointer_address + 2] = 0x00;
    memory[pointer_address + 3] = 0x20;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cs == 0x2000 && cpu.ip == 0x1234 && cpu.sp == 0x9000);
    assert(strcmp(trace, "JMP far m16:16") == 0);

    cpu.status = X86_STATUS_RUNNING;
    cpu.cs = 0;
    cpu.ip = 0;
    memory[1] = 0xEF; /* Register operands are invalid for FF /5. */
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "far JMP requires a memory operand") != NULL);
}

static void test_near_indirect_jump_register_and_memory(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1000;
    cpu.sp = 0x9000;
    cpu.ax = 0x1234;
    memory[0] = 0xFF; memory[1] = 0xE0; /* JMP AX */
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 0x1234 && cpu.cs == 0 && cpu.sp == 0x9000);
    assert(strcmp(trace, "JMP r/m16") == 0);

    cpu.ip = 2;
    memory[2] = 0xFF; memory[3] = 0x26; /* JMP word [0x0100] */
    memory[4] = 0x00; memory[5] = 0x01;
    memory[0x10100] = 0x78;
    memory[0x10101] = 0x56;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ip == 0x5678 && cpu.cs == 0 && cpu.sp == 0x9000);
    assert(strcmp(trace, "JMP r/m16") == 0);
}

static void test_segment_stack_operations(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x4444;
    cpu.es = 0x1111;
    cpu.ss = 0x3000;
    cpu.sp = 0x1000;
    memory[0] = 0x06; /* PUSH ES */
    memory[1] = 0x0E; /* PUSH CS */
    memory[2] = 0x16; /* PUSH SS */
    memory[3] = 0x1E; /* PUSH DS */
    memory[4] = 0x1F; /* POP DS */
    memory[5] = 0x17; /* POP SS */
    memory[6] = 0x07; /* POP ES */
    memory[7] = 0x07; /* POP ES */

    for (uint8_t step = 0; step < 8; ++step) {
        assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    }
    assert(cpu.ds == 0x4444 && cpu.ss == 0x3000 && cpu.es == 0x1111);
    assert(cpu.sp == 0x1000);
    assert(test_read_u16_le(memory + 0x30FF8) == 0x4444);
    assert(test_read_u16_le(memory + 0x30FFA) == 0x3000);
    assert(test_read_u16_le(memory + 0x30FFC) == 0x0000);
    assert(test_read_u16_le(memory + 0x30FFE) == 0x1111);

    cpu.ip = 8;
    cpu.sp = 0x0FF0;
    memory[8] = 0x17; /* POP SS */
    memory[0x30FF0] = 0x00;
    memory[0x30FF1] = 0x50;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ss == 0x5000 && cpu.sp == 0x0FF2);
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

static void test_adc_and_sbb_consume_carry_across_operand_sizes(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    memory[0] = 0x14; memory[1] = 0x00;       /* ADC AL, 0 */
    memory[2] = 0x1C; memory[3] = 0x00;       /* SBB AL, 0 */
    memory[4] = 0x83; memory[5] = 0xD7; memory[6] = 0x00; /* ADC DI, 0 */
    memory[7] = 0x83; memory[8] = 0xDF; memory[9] = 0x00; /* SBB DI, 0 */
    memory[10] = 0x11; memory[11] = 0xD8;     /* ADC AX, BX */
    memory[12] = 0x19; memory[13] = 0xD8;     /* SBB AX, BX */
    memory[14] = 0x80; memory[15] = 0xD0; memory[16] = 0x00; /* ADC AL, 0 */
    memory[17] = 0x80; memory[18] = 0xD8; memory[19] = 0x00; /* SBB AL, 0 */

    cpu.ax = 0;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 1 && (cpu.flags & X86_FLAG_CARRY) == 0);

    cpu.ax = 0;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x00FF);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_AUX | X86_FLAG_SIGN)) ==
           (X86_FLAG_CARRY | X86_FLAG_AUX | X86_FLAG_SIGN));

    cpu.di = 0xFFFF;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.di == 0 && (cpu.flags & X86_FLAG_CARRY) != 0);

    cpu.di = 0;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.di == 0xFFFF && (cpu.flags & X86_FLAG_CARRY) != 0);

    cpu.ax = 0x7FFF;
    cpu.bx = 0;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x8000 && (cpu.flags & X86_FLAG_OVERFLOW) != 0);

    cpu.ax = 0x8000;
    cpu.bx = 0x7FFF;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0 && (cpu.flags & X86_FLAG_OVERFLOW) != 0);

    cpu.ax = 0;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 1 && (cpu.flags & X86_FLAG_CARRY) == 0);
    cpu.ax = 0;
    cpu.flags |= X86_FLAG_CARRY;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x00FF && (cpu.flags & X86_FLAG_CARRY) != 0);
}

static void test_cbw_and_cwd_sign_extend_without_changing_flags(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_CARRY | X86_FLAG_ZERO;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ax = 0x80FF;
    cpu.dx = 0x1234;
    cpu.flags |= preserved_flags;
    memory[0] = 0x98;
    memory[1] = 0x99;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFF && cpu.dx == 0x1234);
    assert((cpu.flags & preserved_flags) == preserved_flags);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.dx == 0xFFFF && (cpu.flags & preserved_flags) == preserved_flags);

    cpu.ip = 0;
    cpu.ax = 0x7F42;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x0042);
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.dx == 0);
}

static void test_unsigned_multiply_byte_and_word_forms(void) {
    X86Cpu cpu;
    static uint8_t memory[X86_MEMORY_SIZE];
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_PARITY | X86_FLAG_AUX |
                                     X86_FLAG_ZERO | X86_FLAG_SIGN;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    memory[0] = 0xF6; memory[1] = 0xE3; /* MUL BL */
    memory[2] = 0xF6; memory[3] = 0xE3; /* MUL BL */
    memory[4] = 0xF7; memory[5] = 0xE3; /* MUL BX */
    memory[6] = 0xF7; memory[7] = 0x27; /* MUL word [BX] */
    memory[8] = 0xF7; memory[9] = 0xFB; /* Unsupported F7 /7 */

    cpu.ax = 0x0010;
    cpu.bx = 0x0010;
    cpu.flags |= preserved_flags;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x0100);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW));
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.ax = 0x000F;
    cpu.bx = 0x0002;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x001E);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW)) == 0);

    cpu.ax = 0xFFFF;
    cpu.bx = 0x0002;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0xFFFE && cpu.dx == 0x0001);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW));

    cpu.ip = 6;
    cpu.ax = 3;
    cpu.bx = 0x0100;
    memory[0x0100] = 4;
    memory[0x0101] = 0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 12 && cpu.dx == 0);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW)) == 0);

    cpu.ip = 8;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported F7 group operation 7") != NULL);
}

static void test_unsigned_divide_word_register_memory_and_errors(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_CARRY | X86_FLAG_PARITY |
                                     X86_FLAG_AUX | X86_FLAG_ZERO |
                                     X86_FLAG_SIGN | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0;
    memory[0] = 0xF7; memory[1] = 0xF3; /* DIV BX */
    memory[2] = 0xF7; memory[3] = 0x36; /* DIV word [0x0100] */
    memory[4] = 0x00; memory[5] = 0x01;
    memory[6] = 0xF7; memory[7] = 0xF3; /* Divide by zero */
    memory[8] = 0xF7; memory[9] = 0xF3; /* Quotient overflow */

    cpu.dx = 1;
    cpu.ax = 0;
    cpu.bx = 0x0100;
    cpu.flags |= preserved_flags;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x0100 && cpu.dx == 0);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.ip = 2;
    cpu.dx = 0;
    cpu.ax = 100;
    memory[0x0100] = 7;
    memory[0x0101] = 0;
    cpu.flags = preserved_flags;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 14 && cpu.dx == 2);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.ip = 6;
    cpu.ax = 0x1234;
    cpu.dx = 0x5678;
    cpu.bx = 0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "divide error") != NULL);
    assert(cpu.ax == 0x1234 && cpu.dx == 0x5678);

    cpu.ip = 8;
    cpu.status = X86_STATUS_RUNNING;
    cpu.ax = 0;
    cpu.dx = 1;
    cpu.bx = 1;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "divide error") != NULL);
    assert(cpu.ax == 0 && cpu.dx == 1);
}

static void test_unsigned_divide_byte_register_memory_and_errors(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_CARRY | X86_FLAG_PARITY |
                                     X86_FLAG_AUX | X86_FLAG_ZERO |
                                     X86_FLAG_SIGN | X86_FLAG_OVERFLOW;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0;
    memory[0] = 0xF6; memory[1] = 0xF3; /* DIV BL */
    memory[2] = 0xF6; memory[3] = 0x36; /* DIV byte [0x0100] */
    memory[4] = 0x00; memory[5] = 0x01;
    memory[6] = 0xF6; memory[7] = 0xF3; /* Divide by zero */
    memory[8] = 0xF6; memory[9] = 0xF3; /* Quotient overflow */

    cpu.ax = 0x0123;
    cpu.bx = 0x0010;
    cpu.flags |= preserved_flags;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x0312);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.ip = 2;
    cpu.ax = 0x0065;
    memory[0x0100] = 7;
    cpu.flags = preserved_flags;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.ax == 0x030E);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.ip = 6;
    cpu.ax = 0x1234;
    cpu.bx = 0;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "divide error") != NULL);
    assert(cpu.ax == 0x1234);

    cpu.ip = 8;
    cpu.status = X86_STATUS_RUNNING;
    cpu.ax = 0x0100;
    cpu.bx = 1;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "divide error") != NULL);
    assert(cpu.ax == 0x0100);
}

static void test_les_loads_register_and_es_from_memory(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_CARRY | X86_FLAG_ZERO;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0x1000;
    cpu.es = 0x2000;
    memory[0] = 0xC4; memory[1] = 0x1E; /* LES BX, [0x0100] */
    memory[2] = 0x00; memory[3] = 0x01;
    memory[4] = 0x26; memory[5] = 0xC4; /* LES CX, ES:[0x0200] */
    memory[6] = 0x0E; memory[7] = 0x00; memory[8] = 0x02;
    memory[9] = 0xC4; memory[10] = 0xC0; /* Invalid register operand */
    memory[0x10100] = 0x34; memory[0x10101] = 0x12;
    memory[0x10102] = 0x9A; memory[0x10103] = 0x78;
    memory[0x20200] = 0xEF; memory[0x20201] = 0xBE;
    memory[0x20202] = 0x21; memory[0x20203] = 0x43;
    cpu.flags |= preserved_flags;

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0x1234 && cpu.es == 0x789A);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.es = 0x2000;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.cx == 0xBEEF && cpu.es == 0x4321);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    cpu.ax = 0x5678;
    cpu.es = 0x9ABC;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "LES requires a memory operand") != NULL);
    assert(cpu.ax == 0x5678 && cpu.es == 0x9ABC);
}

static void test_shr_word_by_cl_register_and_memory_forms(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[1024] = {0};
    char trace[128];

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0;
    memory[0] = 0xD3; memory[1] = 0xEB; /* SHR BX, CL */
    memory[2] = 0xD3; memory[3] = 0x2E; /* SHR word [0x0100], CL */
    memory[4] = 0x00; memory[5] = 0x01;
    memory[6] = 0xD3; memory[7] = 0xEB; /* SHR BX, CL */
    memory[8] = 0xD3; memory[9] = 0xEB; /* SHR BX, CL */
    memory[10] = 0xD3; memory[11] = 0xF3; /* Unsupported D3 /6 */
    memory[12] = 0xD1; memory[13] = 0xEE; /* SHR SI, 1 */
    memory[14] = 0xD1; memory[15] = 0x2E; /* SHR word [0x0100], 1 */
    memory[16] = 0x00; memory[17] = 0x01;

    cpu.bx = 0x8001;
    cpu.cx = 1;
    cpu.flags |= X86_FLAG_AUX | X86_FLAG_ZERO | X86_FLAG_SIGN;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0x4000);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
                         X86_FLAG_PARITY | X86_FLAG_AUX)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
            X86_FLAG_PARITY | X86_FLAG_AUX));
    assert((cpu.flags & (X86_FLAG_ZERO | X86_FLAG_SIGN)) == 0);

    cpu.cx = 2;
    memory[0x0100] = 0x03;
    memory[0x0101] = 0x00;
    cpu.flags = X86_FLAG_OVERFLOW | X86_FLAG_AUX;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x0100] == 0 && memory[0x0101] == 0);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_ZERO |
                         X86_FLAG_PARITY | X86_FLAG_OVERFLOW |
                         X86_FLAG_AUX)) ==
           (X86_FLAG_CARRY | X86_FLAG_ZERO | X86_FLAG_PARITY |
            X86_FLAG_OVERFLOW | X86_FLAG_AUX));

    cpu.bx = 0xBEEF;
    cpu.cx = 0x0020;
    cpu.flags = X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
                X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0xBEEF);
    assert(cpu.flags == (X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
                         X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW));

    cpu.ip = 6;
    cpu.bx = 0xFFFF;
    cpu.cx = 17;
    cpu.flags = X86_FLAG_CARRY | X86_FLAG_OVERFLOW | X86_FLAG_AUX;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
                         X86_FLAG_AUX | X86_FLAG_ZERO)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
            X86_FLAG_AUX | X86_FLAG_ZERO));

    cpu.ip = 8;
    cpu.bx = 0x8000;
    cpu.cx = 16;
    cpu.flags = X86_FLAG_OVERFLOW;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.bx == 0);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
                         X86_FLAG_ZERO | X86_FLAG_PARITY)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
            X86_FLAG_ZERO | X86_FLAG_PARITY));

    cpu.ip = 10;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported D3 group operation 6") != NULL);

    cpu.status = X86_STATUS_RUNNING;
    cpu.ip = 12;
    cpu.si = 0x8001;
    cpu.flags = X86_FLAG_AUX | X86_FLAG_ZERO | X86_FLAG_SIGN;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.si == 0x4000);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
                         X86_FLAG_PARITY | X86_FLAG_AUX |
                         X86_FLAG_ZERO | X86_FLAG_SIGN)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW |
            X86_FLAG_PARITY | X86_FLAG_AUX));
    assert(strcmp(trace, "SHR r/m16, 1") == 0);

    cpu.ip = 14;
    memory[0x0100] = 0x03;
    memory[0x0101] = 0x80;
    cpu.flags = X86_FLAG_AUX;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x0100] == 0x01 && memory[0x0101] == 0x40);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW | X86_FLAG_AUX)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW | X86_FLAG_AUX));
}

static void test_ror_byte_by_one_register_and_memory_forms(void) {
    X86Cpu cpu;
    uint8_t memory[X86_MEMORY_SIZE] = {0};
    uint8_t disk[X86_SECTOR_SIZE] = {0};
    char trace[128];
    const uint16_t preserved_flags = X86_FLAG_PARITY | X86_FLAG_AUX |
                                     X86_FLAG_ZERO | X86_FLAG_SIGN;

    x86_cpu_reset(&cpu);
    cpu.cs = 0;
    cpu.ds = 0;
    memory[0] = 0xD0; memory[1] = 0xC9; /* ROR CL, 1 */
    memory[2] = 0xD0; memory[3] = 0x0E; /* ROR byte [0x0100], 1 */
    memory[4] = 0x00; memory[5] = 0x01;
    memory[6] = 0xD0; memory[7] = 0xD1; /* Unsupported D0 /2 */

    cpu.cx = 0x0001;
    cpu.flags |= preserved_flags;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert((cpu.cx & 0x00FF) == 0x80);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW)) ==
           (X86_FLAG_CARRY | X86_FLAG_OVERFLOW));
    assert((cpu.flags & preserved_flags) == preserved_flags);

    memory[0x0100] = 0x02;
    cpu.flags |= X86_FLAG_CARRY | X86_FLAG_OVERFLOW;
    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(memory[0x0100] == 0x01);
    assert((cpu.flags & (X86_FLAG_CARRY | X86_FLAG_OVERFLOW)) == 0);
    assert((cpu.flags & preserved_flags) == preserved_flags);

    assert(x86_step(&cpu, memory, disk, sizeof(disk), trace, sizeof(trace)) == 1);
    assert(cpu.status == X86_STATUS_FAULT);
    assert(strstr(trace, "unsupported D0 group operation 2") != NULL);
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
    test_cmp_ax_immediate_word();
    test_xchg_ax_with_general_registers();
    test_xchg_byte_register_and_memory_operands();
    test_relative_jump_and_unsupported_opcode();
    test_cli_sti_toggle_interrupt_flag();
    test_cld_std_toggle_direction_flag();
    test_inc_dec_and_loop_control_flow();
    test_bios_reads_floppy_sector_to_es_bx();
    test_bios_reports_invalid_sector();
    test_bios_requests_git_backed_hard_disk_read();
    test_bios_teletype_writes_text_video_memory();
    test_generic_interrupt_iret_and_flags_stack();
    test_modrm_register_and_memory_moves();
    test_move_segment_register_to_register_and_memory();
    test_stack_calls_and_returns();
    test_far_indirect_jump_from_memory();
    test_near_indirect_jump_register_and_memory();
    test_segment_stack_operations();
    test_modrm_alu_results_and_flags();
    test_byte_register_memory_moves_and_alu();
    test_adc_and_sbb_consume_carry_across_operand_sizes();
    test_cbw_and_cwd_sign_extend_without_changing_flags();
    test_unsigned_multiply_byte_and_word_forms();
    test_unsigned_divide_byte_register_memory_and_errors();
    test_unsigned_divide_word_register_memory_and_errors();
    test_les_loads_register_and_es_from_memory();
    test_shr_word_by_cl_register_and_memory_forms();
    test_ror_byte_by_one_register_and_memory_forms();
    test_segment_overrides_select_memory_segment();
    test_string_instructions_and_repeat_prefixes();
    puts("x86 CPU tests passed");
    return 0;
}
