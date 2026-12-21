/* Focused instruction, flag, segmentation, and serialization tests for IA-32. */
#include "../pc/ia32_cpu.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_32_bit_arithmetic_and_state_round_trip(void) {
    IA32Cpu cpu;
    uint8_t memory[32] = {0};
    uint8_t state[IA32_CPU_STATE_SIZE];
    char trace[128];

    ia32_cpu_reset(&cpu);
    memory[0] = 0xB8; /* MOV EAX, 0xFFFFFFFF */
    memory[1] = 0xFF;
    memory[2] = 0xFF;
    memory[3] = 0xFF;
    memory[4] = 0xFF;
    memory[5] = 0x05; /* ADD EAX, 1 */
    memory[6] = 0x01;
    memory[7] = 0x00;
    memory[8] = 0x00;
    memory[9] = 0x00;
    memory[10] = 0xF4;

    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[0] == 0xFFFFFFFF);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[0] == 0);
    assert((cpu.eflags & (IA32_FLAG_CARRY | IA32_FLAG_ZERO)) ==
           (IA32_FLAG_CARRY | IA32_FLAG_ZERO));
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.status == IA32_STATUS_HALTED);

    ia32_cpu_encode(&cpu, state);
    IA32Cpu restored;
    memset(&restored, 0, sizeof(restored));
    assert(ia32_cpu_decode(&restored, state, sizeof(state)) == 1);
    assert(restored.regs[0] == 0);
    assert(restored.eip == cpu.eip);
    assert(restored.cycles == 3);
    assert(restored.status == IA32_STATUS_HALTED);
    assert(restored.cr0 == cpu.cr0);
    assert(restored.segments[IA32_SEG_CS].limit == UINT32_MAX);

    IA32Cpu legacy;
    assert(ia32_cpu_decode(&legacy, state, IA32_CPU_LEGACY_STATE_SIZE) == 1);
    assert(legacy.cr0 == 0x10);
    assert(legacy.segments[IA32_SEG_DS].limit == UINT32_MAX);
}

static void test_jump_and_out_of_bounds_fault(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {0xEB, 0x01, 0x90, 0xB8, 0x11, 0x22, 0x33, 0x44, 0xF4};
    char trace[128];

    ia32_cpu_reset(&cpu);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.eip == 3);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[0] == 0x44332211);

    cpu.eip = sizeof(memory);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.status == IA32_STATUS_FAULT);
    assert(strstr(trace, "out of bounds") != NULL);
}

static void test_cli_sti_toggle_interrupt_flag(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {0xFA, 0xFB};
    char trace[128];
    const uint32_t preserved_flags =
        IA32_FLAG_CARRY | IA32_FLAG_ZERO | IA32_FLAG_OVERFLOW;

    ia32_cpu_reset(&cpu);
    cpu.eflags |= IA32_FLAG_INTERRUPT | preserved_flags;
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "CLI") == 0);
    assert((cpu.eflags & (IA32_FLAG_INTERRUPT | preserved_flags)) == preserved_flags);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "STI") == 0);
    assert((cpu.eflags & (IA32_FLAG_INTERRUPT | preserved_flags)) ==
           (IA32_FLAG_INTERRUPT | preserved_flags));
}

static void test_cld_std_toggle_direction_flag(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {0xFC, 0xFD};
    char trace[128];
    const uint32_t preserved_flags = IA32_FLAG_CARRY | IA32_FLAG_ZERO;

    ia32_cpu_reset(&cpu);
    cpu.eflags |= IA32_FLAG_DIRECTION | preserved_flags;
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "CLD") == 0);
    assert((cpu.eflags & (IA32_FLAG_DIRECTION | preserved_flags)) == preserved_flags);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(strcmp(trace, "STD") == 0);
    assert((cpu.eflags & (IA32_FLAG_DIRECTION | preserved_flags)) ==
           (IA32_FLAG_DIRECTION | preserved_flags));
}

static void test_cwde_and_cdq_sign_extend_without_changing_flags(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {0x98, 0x99};
    char trace[128];
    const uint32_t preserved_flags = IA32_FLAG_CARRY | IA32_FLAG_ZERO;

    ia32_cpu_reset(&cpu);
    cpu.regs[0] = 0x000080FF;
    cpu.regs[2] = 0x12345678;
    cpu.eflags |= preserved_flags;
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[0] == 0xFFFF80FF && cpu.regs[2] == 0x12345678);
    assert((cpu.eflags & preserved_flags) == preserved_flags);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[2] == UINT32_MAX);
    assert((cpu.eflags & preserved_flags) == preserved_flags);

    cpu.eip = 0;
    cpu.regs[0] = 0x00007F42;
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[0] == 0x00007F42);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.regs[2] == 0);
}

static void test_rejects_truncated_instruction(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {0xB8, 0x01, 0x02};
    char trace[128];

    ia32_cpu_reset(&cpu);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.status == IA32_STATUS_FAULT);
    assert(strstr(trace, "truncated MOV") != NULL);
}

static void test_absolute_memory_load_and_store(void) {
    IA32Cpu cpu;
    uint8_t memory[64] = {
        0xB8, 0x78, 0x56, 0x34, 0x12,       /* MOV EAX, 0x12345678 */
        0xA3, 0x20, 0x00, 0x00, 0x00,       /* MOV [0x20], EAX */
        0xB8, 0x00, 0x00, 0x00, 0x00,       /* MOV EAX, 0 */
        0xA1, 0x20, 0x00, 0x00, 0x00,       /* MOV EAX, [0x20] */
        0xF4                                /* HLT */
    };
    char trace[128];

    ia32_cpu_reset(&cpu);
    for (uint8_t i = 0; i < 5; ++i) {
        assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    }

    assert(cpu.regs[0] == 0x12345678);
    assert(memory[0x20] == 0x78);
    assert(memory[0x21] == 0x56);
    assert(memory[0x22] == 0x34);
    assert(memory[0x23] == 0x12);
    assert(cpu.status == IA32_STATUS_HALTED);
}

static void test_rejects_out_of_bounds_memory_access(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {0xA3, 0x0E, 0x00, 0x00, 0x00};
    char trace[128];

    ia32_cpu_reset(&cpu);
    cpu.regs[0] = 0x12345678;
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.status == IA32_STATUS_FAULT);
    assert(strstr(trace, "memory write out of bounds") != NULL);
}

static void test_modrm_register_arithmetic_and_conditional_jump(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {
        0xB8, 0x07, 0x00, 0x00, 0x00,       /* MOV EAX, 7 */
        0xB9, 0x03, 0x00, 0x00, 0x00,       /* MOV ECX, 3 */
        0x01, 0xC8,                         /* ADD EAX, ECX */
        0x83, 0xF8, 0x0A,                   /* CMP EAX, 10 */
        0xBA, 0x44, 0x33, 0x22, 0x11,       /* MOV EDX, 0x11223344 */
        0x74, 0x05,                         /* JZ over MOV EDX, 0 */
        0xBA, 0x00, 0x00, 0x00, 0x00,
        0xF4                                /* HLT */
    };
    char trace[128];

    ia32_cpu_reset(&cpu);
    for (uint8_t i = 0; i < 7; ++i) {
        assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    }

    assert(cpu.regs[0] == 10);
    assert(cpu.regs[2] == 0x11223344);
    assert((cpu.eflags & IA32_FLAG_ZERO) != 0);
    assert(cpu.status == IA32_STATUS_HALTED);
}

static void test_modrm_sib_memory_addressing(void) {
    IA32Cpu cpu;
    uint8_t memory[128] = {
        0xB8, 0x78, 0x56, 0x34, 0x12,       /* MOV EAX, 0x12345678 */
        0xBB, 0x40, 0x00, 0x00, 0x00,       /* MOV EBX, 0x40 */
        0xB9, 0x02, 0x00, 0x00, 0x00,       /* MOV ECX, 2 */
        0x89, 0x44, 0x8B, 0x04,             /* MOV [EBX+ECX*4+4], EAX */
        0x8B, 0x54, 0x8B, 0x04,             /* MOV EDX, [EBX+ECX*4+4] */
        0xF4                                /* HLT */
    };
    char trace[128];

    ia32_cpu_reset(&cpu);
    for (uint8_t i = 0; i < 6; ++i) {
        assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    }

    assert(cpu.regs[2] == 0x12345678);
    assert(memory[0x4C] == 0x78);
    assert(memory[0x4D] == 0x56);
    assert(memory[0x4E] == 0x34);
    assert(memory[0x4F] == 0x12);
    assert(cpu.status == IA32_STATUS_HALTED);
}

static void test_call_ret_and_stack_register_restore(void) {
    IA32Cpu cpu;
    uint8_t memory[256] = {
        0xE8, 0x06, 0x00, 0x00, 0x00,       /* CALL subroutine */
        0xB8, 0x11, 0x00, 0x00, 0x00,       /* MOV EAX, 0x11 */
        0xF4,                               /* HLT */
        0xB8, 0x22, 0x00, 0x00, 0x00,       /* subroutine: MOV EAX, 0x22 */
        0xC3                                /* RET */
    };
    char trace[128];

    ia32_cpu_reset(&cpu);
    cpu.regs[4] = 0xF0;
    for (uint8_t i = 0; i < 5; ++i) {
        assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    }

    assert(cpu.regs[0] == 0x11);
    assert(cpu.regs[4] == 0xF0);
    assert(cpu.status == IA32_STATUS_HALTED);
}

static void write_descriptor(
    uint8_t *memory,
    uint32_t address,
    uint32_t base,
    uint32_t limit,
    uint8_t access,
    uint8_t flags
) {
    memory[address] = (uint8_t)limit;
    memory[address + 1] = (uint8_t)(limit >> 8);
    memory[address + 2] = (uint8_t)base;
    memory[address + 3] = (uint8_t)(base >> 8);
    memory[address + 4] = (uint8_t)(base >> 16);
    memory[address + 5] = access;
    memory[address + 6] = (uint8_t)(((limit >> 16) & 0x0F) | flags);
    memory[address + 7] = (uint8_t)(base >> 24);
}

static void prepare_protected_mode_program(uint8_t *memory, uint8_t data_offset) {
    const uint8_t program[] = {
        0x0F, 0x01, 0x15, 0x80, 0x00, 0x00, 0x00, /* LGDT [0x80] */
        0xB8, 0x01, 0x00, 0x00, 0x00,             /* MOV EAX, 1 */
        0x0F, 0x22, 0xC0,                         /* MOV CR0, EAX */
        0xEA, 0x16, 0x00, 0x00, 0x00, 0x08, 0x00, /* JMP 0008:0x16 */
        0xB8, 0x10, 0x00, 0x00, 0x00,             /* MOV EAX, 0x10 */
        0x8E, 0xD8,                               /* MOV DS, AX */
        0xBB, data_offset, 0x00, 0x00, 0x00,     /* MOV EBX, data_offset */
        0xB8, 0x78, 0x56, 0x34, 0x12,             /* MOV EAX, 0x12345678 */
        0x89, 0x03,                               /* MOV [EBX], EAX */
        0xF4                                      /* HLT */
    };
    memcpy(memory, program, sizeof(program));
    memory[0x80] = 0x17;
    memory[0x81] = 0x00;
    memory[0x82] = 0x00;
    memory[0x83] = 0x01;
    memory[0x84] = 0x00;
    memory[0x85] = 0x00;
    write_descriptor(memory, 0x108, 0, 0xFFFFF, 0x9A, 0xC0);
    write_descriptor(memory, 0x110, 0x300, 0xFF, 0x92, 0x40);
}

static void test_protected_mode_transition_and_segment_base(void) {
    IA32Cpu cpu;
    IA32Cpu restored;
    uint8_t memory[1024] = {0};
    uint8_t state[IA32_CPU_STATE_SIZE];
    char trace[128];

    ia32_cpu_reset(&cpu);
    prepare_protected_mode_program(memory, 0x20);
    for (uint8_t i = 0; i < 10; ++i) {
        assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
        assert(cpu.status == IA32_STATUS_RUNNING || i == 9);
    }

    assert(cpu.status == IA32_STATUS_HALTED);
    assert((cpu.cr0 & IA32_CR0_PE) != 0);
    assert(cpu.gdtr_base == 0x100);
    assert(cpu.gdtr_limit == 0x17);
    assert(cpu.segments[IA32_SEG_CS].selector == 0x08);
    assert(cpu.segments[IA32_SEG_DS].selector == 0x10);
    assert(cpu.segments[IA32_SEG_DS].base == 0x300);
    assert(memcmp(memory + 0x320, "\x78\x56\x34\x12", 4) == 0);

    ia32_cpu_encode(&cpu, state);
    assert(ia32_cpu_decode(&restored, state, sizeof(state)) == 1);
    assert(restored.cr0 == cpu.cr0);
    assert(restored.gdtr_base == cpu.gdtr_base);
    assert(restored.segments[IA32_SEG_CS].selector == 0x08);
    assert(restored.segments[IA32_SEG_DS].base == 0x300);
    assert(restored.segments[IA32_SEG_DS].limit == 0xFF);
}

static void test_protected_mode_segment_limit_fault(void) {
    IA32Cpu cpu;
    uint8_t memory[1024] = {0};
    char trace[128];

    ia32_cpu_reset(&cpu);
    prepare_protected_mode_program(memory, 0xFE);
    for (uint8_t i = 0; i < 9; ++i) {
        assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    }

    assert(cpu.status == IA32_STATUS_FAULT);
    assert(strstr(trace, "ModR/M") != NULL);
}

static void test_paging_enable_is_rejected(void) {
    IA32Cpu cpu;
    uint8_t memory[] = {
        0xB8, 0x00, 0x00, 0x00, 0x80, /* MOV EAX, 0x80000000 */
        0x0F, 0x22, 0xC0              /* MOV CR0, EAX */
    };
    char trace[128];

    ia32_cpu_reset(&cpu);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(ia32_step(&cpu, memory, sizeof(memory), trace, sizeof(trace)) == 1);
    assert(cpu.status == IA32_STATUS_FAULT);
    assert(strstr(trace, "paging is not implemented") != NULL);
}

int main(void) {
    test_32_bit_arithmetic_and_state_round_trip();
    test_jump_and_out_of_bounds_fault();
    test_cli_sti_toggle_interrupt_flag();
    test_cld_std_toggle_direction_flag();
    test_cwde_and_cdq_sign_extend_without_changing_flags();
    test_rejects_truncated_instruction();
    test_absolute_memory_load_and_store();
    test_rejects_out_of_bounds_memory_access();
    test_modrm_register_arithmetic_and_conditional_jump();
    test_modrm_sib_memory_addressing();
    test_call_ret_and_stack_register_restore();
    test_protected_mode_transition_and_segment_base();
    test_protected_mode_segment_limit_fault();
    test_paging_enable_is_rejected();
    puts("IA-32 CPU tests passed");
    return 0;
}
