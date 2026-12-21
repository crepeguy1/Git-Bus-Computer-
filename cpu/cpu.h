#ifndef GIT_CPU_H
#define GIT_CPU_H

/* Packed CPU state layout shared by the C instruction core and Rust runner. */

#include <stdint.h>

#define RAM_SIZE   4096
#define VRAM_SIZE  256
#define IO_SIZE    16

#define FLAG_ZERO  0x01
#define FLAG_CARRY 0x02

#define STATUS_RUNNING 0x00
#define STATUS_HALTED  0x01
#define STATUS_FAULT   0xFF

#pragma pack(push, 1)
typedef struct {
    uint16_t pc;       // 0x00: Program Counter
    uint16_t sp;       // 0x02: Stack Pointer
    uint8_t  flags;    // 0x04: Bit 0 = Z, Bit 1 = C
    uint8_t  status;   // 0x05: 0x00 = RUNNING, 0x01 = HALTED, 0xFF = FAULT
    uint8_t  r[8];     // 0x06..0x0D: R0..R7
    uint16_t cycles;   // 0x0E: Total executed instructions
} CpuState;
#pragma pack(pop)

// Return bitmask of chips modified during this instruction:
// Bit 0 (1) = cpu.bin, Bit 1 (2) = ram.bin, Bit 2 (4) = vram.bin, Bit 3 (8) = io.bin
uint8_t cpu_step(
    CpuState *cpu,
    uint8_t *ram,
    uint8_t *vram,
    uint8_t *io,
    char *trace_out,
    uint32_t trace_cap
);

#endif
