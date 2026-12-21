#ifndef GIT_RAM_X86_CPU_H
#define GIT_RAM_X86_CPU_H

/* Real-mode CPU state ABI, execution statuses, and the instruction-step API. */

#include <stddef.h>
#include <stdint.h>

#define X86_MEMORY_SIZE (1u << 20)
#define X86_FLOPPY_SIZE 1474560u
#define X86_SECTOR_SIZE 512u
#define X86_CPU_LEGACY_STATE_SIZE 40
#define X86_CPU_STATE_SIZE 54

#define X86_CR0_PE 0x00000001u

#define X86_FLAG_CARRY    0x0001
#define X86_FLAG_PARITY   0x0004
#define X86_FLAG_AUX      0x0010
#define X86_FLAG_ZERO     0x0040
#define X86_FLAG_SIGN     0x0080
#define X86_FLAG_TRAP     0x0100
#define X86_FLAG_INTERRUPT 0x0200
#define X86_FLAG_DIRECTION 0x0400
#define X86_FLAG_OVERFLOW 0x0800

#define X86_BIOS_DISK_VECTOR 0xF1
#define X86_BIOS_VIDEO_VECTOR 0xF0

typedef enum {
    X86_STATUS_RUNNING = 0,
    X86_STATUS_HALTED = 1,
    X86_STATUS_HANDOFF = 2,
    X86_STATUS_DISK_REQUEST = 3,
    X86_STATUS_FAULT = 0xFF
} X86Status;

typedef struct {
    uint16_t ax, cx, dx, bx;
    uint16_t sp, bp, si, di;
    uint16_t cs, ds, ss, es;
    uint16_t ip, flags;
    uint64_t cycles;
    X86Status status;
    uint32_t cr0;
    uint32_t gdtr_base;
    uint16_t gdtr_limit;
    uint32_t handoff_eip;
} X86Cpu;

void x86_cpu_reset(X86Cpu *cpu);
int x86_cpu_decode(X86Cpu *cpu, const uint8_t *state, size_t state_size);
void x86_cpu_encode(const X86Cpu *cpu, uint8_t state[X86_CPU_STATE_SIZE]);
uint8_t x86_step(
    X86Cpu *cpu,
    uint8_t *memory,
    const uint8_t *disk,
    size_t disk_size,
    char *trace_out,
    uint32_t trace_cap
);
uint32_t x86_physical_address(uint16_t segment, uint16_t offset);

#endif
