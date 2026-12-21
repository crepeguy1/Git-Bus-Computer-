#ifndef GIT_RAM_IA32_CPU_H
#define GIT_RAM_IA32_CPU_H

/* IA-32 register state, cached segments, flags, and serialized-state interface. */

#include <stddef.h>
#include <stdint.h>

#define IA32_CPU_LEGACY_STATE_SIZE 56
#define IA32_CPU_STATE_SIZE 138
#define IA32_MEMORY_SIZE (128u * 1024u * 1024u)

#define IA32_CR0_PE 0x00000001u
#define IA32_CR0_PG 0x80000000u

#define IA32_FLAG_CARRY     0x00000001u
#define IA32_FLAG_PARITY    0x00000004u
#define IA32_FLAG_AUX       0x00000010u
#define IA32_FLAG_ZERO      0x00000040u
#define IA32_FLAG_SIGN      0x00000080u
#define IA32_FLAG_INTERRUPT 0x00000200u
#define IA32_FLAG_DIRECTION 0x00000400u
#define IA32_FLAG_OVERFLOW  0x00000800u

typedef enum {
    IA32_STATUS_RUNNING = 0,
    IA32_STATUS_HALTED = 1,
    IA32_STATUS_FAULT = 0xFF
} IA32Status;

typedef enum {
    IA32_SEG_CS = 0,
    IA32_SEG_DS = 1,
    IA32_SEG_ES = 2,
    IA32_SEG_SS = 3,
    IA32_SEG_FS = 4,
    IA32_SEG_GS = 5,
    IA32_SEG_COUNT = 6
} IA32SegmentIndex;

typedef struct {
    uint16_t selector;
    uint32_t base;
    uint32_t limit;
    uint8_t access;
    uint8_t flags;
} IA32Segment;

typedef struct {
    uint32_t regs[8];
    uint32_t eip;
    uint32_t eflags;
    uint64_t cycles;
    IA32Status status;
    uint32_t cr0;
    uint32_t gdtr_base;
    uint16_t gdtr_limit;
    IA32Segment segments[IA32_SEG_COUNT];
} IA32Cpu;

void ia32_cpu_reset(IA32Cpu *cpu);
int ia32_cpu_decode(IA32Cpu *cpu, const uint8_t *state, size_t state_size);
void ia32_cpu_encode(const IA32Cpu *cpu, uint8_t state[IA32_CPU_STATE_SIZE]);
uint8_t ia32_step(
    IA32Cpu *cpu,
    uint8_t *memory,
    size_t memory_size,
    char *trace_out,
    uint32_t trace_cap
);

#endif
