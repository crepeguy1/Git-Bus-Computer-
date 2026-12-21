/* Implements one instruction per call and reports which Git-backed chips changed. */
#include "cpu.h"
#include <stdio.h>
#include <string.h>

#define DIRTY_CPU  0x01
#define DIRTY_RAM  0x02
#define DIRTY_VRAM 0x04
#define DIRTY_IO   0x08

static inline void update_zero(CpuState *cpu, uint8_t val) {
    if (val == 0) cpu->flags |= FLAG_ZERO;
    else          cpu->flags &= ~FLAG_ZERO;
}

uint8_t cpu_step(
    CpuState *cpu,
    uint8_t *ram,
    uint8_t *vram,
    uint8_t *io,
    char *trace_out,
    uint32_t trace_cap
) {
    /*
     * The toy ISA uses fixed four-byte instructions. PC is advanced before
     * dispatch; each case adds RAM/VRAM/I/O bits when it changes those chips.
     */
    if (cpu->status != STATUS_RUNNING) {
        snprintf(trace_out, trace_cap, "IDLE (status=0x%02X)", cpu->status);
        return 0;
    }

    if (cpu->pc + 4 > RAM_SIZE) {
        cpu->status = STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: PC out of bounds (0x%04X)", cpu->pc);
        return DIRTY_CPU;
    }

    uint8_t op   = ram[cpu->pc];
    uint8_t arg1 = ram[cpu->pc + 1];
    uint8_t arg2 = ram[cpu->pc + 2];
    uint8_t arg3 = ram[cpu->pc + 3];
    uint16_t addr16 = (uint16_t)arg2 | ((uint16_t)arg3 << 8);

    cpu->pc += 4;
    cpu->cycles += 1;
    uint8_t dirty = DIRTY_CPU;

    switch (op) {
        case 0x00: // NOP
            snprintf(trace_out, trace_cap, "NOP");
            break;

        case 0x01: // HALT
            cpu->status = STATUS_HALTED;
            snprintf(trace_out, trace_cap, "HALT");
            break;

        case 0x02: // LDI Rd, Imm8
            cpu->r[arg1 & 7] = arg2;
            snprintf(trace_out, trace_cap, "LDI R%u, 0x%02X", arg1 & 7, arg2);
            break;

        case 0x03: // MOV Rd, Rs
            cpu->r[arg1 & 7] = cpu->r[arg2 & 7];
            snprintf(trace_out, trace_cap, "MOV R%u, R%u", arg1 & 7, arg2 & 7);
            break;

        case 0x04: // LOAD Rd, Addr16
            if (addr16 >= RAM_SIZE) { cpu->status = STATUS_FAULT; break; }
            cpu->r[arg1 & 7] = ram[addr16];
            snprintf(trace_out, trace_cap, "LOAD R%u, [0x%04X] (=0x%02X)", arg1 & 7, addr16, cpu->r[arg1 & 7]);
            break;

        case 0x05: // STORE Rs, Addr16
            if (addr16 >= RAM_SIZE) { cpu->status = STATUS_FAULT; break; }
            ram[addr16] = cpu->r[arg1 & 7];
            dirty |= DIRTY_RAM;
            snprintf(trace_out, trace_cap, "STORE R%u (=0x%02X) -> [0x%04X]", arg1 & 7, ram[addr16], addr16);
            break;

        case 0x06: { // LOADR Rd, Raddr_lo, Raddr_hi
            uint16_t ptr = (uint16_t)cpu->r[arg2 & 7] | ((uint16_t)cpu->r[arg3 & 7] << 8);
            if (ptr >= RAM_SIZE) { cpu->status = STATUS_FAULT; break; }
            cpu->r[arg1 & 7] = ram[ptr];
            snprintf(trace_out, trace_cap, "LOADR R%u, [0x%04X]", arg1 & 7, ptr);
            break;
        }

        case 0x07: { // STORER Rs, Raddr_lo, Raddr_hi
            uint16_t ptr = (uint16_t)cpu->r[arg2 & 7] | ((uint16_t)cpu->r[arg3 & 7] << 8);
            if (ptr >= RAM_SIZE) { cpu->status = STATUS_FAULT; break; }
            ram[ptr] = cpu->r[arg1 & 7];
            dirty |= DIRTY_RAM;
            snprintf(trace_out, trace_cap, "STORER R%u -> [0x%04X]", arg1 & 7, ptr);
            break;
        }

        case 0x10: { // ADD Rd, Rs
            uint8_t d = arg1 & 7, s = arg2 & 7;
            uint16_t res = (uint16_t)cpu->r[d] + (uint16_t)cpu->r[s];
            if (res > 0xFF) cpu->flags |= FLAG_CARRY; else cpu->flags &= ~FLAG_CARRY;
            cpu->r[d] = (uint8_t)(res & 0xFF);
            update_zero(cpu, cpu->r[d]);
            snprintf(trace_out, trace_cap, "ADD R%u, R%u (=0x%02X)", d, s, cpu->r[d]);
            break;
        }

        case 0x11: { // SUB Rd, Rs
            uint8_t d = arg1 & 7, s = arg2 & 7;
            if (cpu->r[d] >= cpu->r[s]) cpu->flags |= FLAG_CARRY; else cpu->flags &= ~FLAG_CARRY;
            cpu->r[d] = (uint8_t)(cpu->r[d] - cpu->r[s]);
            update_zero(cpu, cpu->r[d]);
            snprintf(trace_out, trace_cap, "SUB R%u, R%u (=0x%02X)", d, s, cpu->r[d]);
            break;
        }

        case 0x12: { // XOR Rd, Rs
            uint8_t d = arg1 & 7, s = arg2 & 7;
            cpu->r[d] ^= cpu->r[s];
            update_zero(cpu, cpu->r[d]);
            snprintf(trace_out, trace_cap, "XOR R%u, R%u (=0x%02X)", d, s, cpu->r[d]);
            break;
        }

        case 0x13: { // AND Rd, Rs
            uint8_t d = arg1 & 7, s = arg2 & 7;
            cpu->r[d] &= cpu->r[s];
            update_zero(cpu, cpu->r[d]);
            snprintf(trace_out, trace_cap, "AND R%u, R%u (=0x%02X)", d, s, cpu->r[d]);
            break;
        }

        case 0x20: // JMP Addr16
            cpu->pc = addr16;
            snprintf(trace_out, trace_cap, "JMP 0x%04X", addr16);
            break;

        case 0x21: // JZ Addr16
            if (cpu->flags & FLAG_ZERO) cpu->pc = addr16;
            snprintf(trace_out, trace_cap, "JZ 0x%04X", addr16);
            break;

        case 0x22: // JNZ Addr16
            if (!(cpu->flags & FLAG_ZERO)) cpu->pc = addr16;
            snprintf(trace_out, trace_cap, "JNZ 0x%04X", addr16);
            break;

        case 0x23: // CALL Addr16
            if (cpu->sp < 0x0102) { cpu->status = STATUS_FAULT; break; }
            cpu->sp -= 2;
            ram[cpu->sp]     = (uint8_t)(cpu->pc & 0xFF);
            ram[cpu->sp + 1] = (uint8_t)((cpu->pc >> 8) & 0xFF);
            cpu->pc = addr16;
            dirty |= DIRTY_RAM;
            snprintf(trace_out, trace_cap, "CALL 0x%04X", addr16);
            break;

        case 0x24: // RET
            if (cpu->sp > 0x01FD) { cpu->status = STATUS_FAULT; break; }
            cpu->pc = (uint16_t)ram[cpu->sp] | ((uint16_t)ram[cpu->sp + 1] << 8);
            cpu->sp += 2;
            snprintf(trace_out, trace_cap, "RET -> 0x%04X", cpu->pc);
            break;

        case 0x30: // CLS
            memset(vram, 0, VRAM_SIZE);
            dirty |= DIRTY_VRAM;
            snprintf(trace_out, trace_cap, "CLS");
            break;

        case 0x31: { // DRAW Rx, Ry, Height
            uint8_t x0 = cpu->r[arg1 & 7] % 64;
            uint8_t y0 = cpu->r[arg2 & 7] % 32;
            uint8_t h  = arg3;
            uint16_t sprite_ptr = (uint16_t)cpu->r[6] | ((uint16_t)cpu->r[7] << 8);

            cpu->flags &= ~FLAG_CARRY; // Bit 1 tracks sprite collision
            for (uint8_t row = 0; row < h; row++) {
                if (sprite_ptr + row >= RAM_SIZE) break;
                uint8_t sprite_byte = ram[sprite_ptr + row];
                uint8_t py = (y0 + row) % 32;

                for (uint8_t bit = 0; bit < 8; bit++) {
                    if (sprite_byte & (0x80 >> bit)) {
                        uint8_t px = (x0 + bit) % 64;
                        uint16_t byte_idx = (py * 8) + (px / 8);
                        uint8_t mask = (uint8_t)(0x80 >> (px % 8));

                        if (vram[byte_idx] & mask) {
                            cpu->flags |= FLAG_CARRY;
                        }
                        vram[byte_idx] ^= mask;
                    }
                }
            }
            dirty |= DIRTY_VRAM;
            snprintf(trace_out, trace_cap, "DRAW (%u, %u) h=%u", x0, y0, h);
            break;
        }

        case 0x40: { // INKEY Rd
            uint8_t d = arg1 & 7;
            cpu->r[d] = io[0x00];
            if (io[0x01] == 0x01) {
                cpu->flags &= ~FLAG_ZERO;
                io[0x01] = 0x00;
                dirty |= DIRTY_IO;
            } else {
                cpu->flags |= FLAG_ZERO;
            }
            snprintf(trace_out, trace_cap, "INKEY R%u (=0x%02X)", d, cpu->r[d]);
            break;
        }

        case 0x50: // DMAREAD Rsec, Addr16
            io[0x02] = 0x01; // DMA_CMD = READ_SECTOR
            io[0x03] = cpu->r[arg1 & 7];
            io[0x04] = (uint8_t)(addr16 & 0xFF);
            io[0x05] = (uint8_t)((addr16 >> 8) & 0xFF);
            io[0x06] = 0x01; // DMA_STATUS = BUSY
            dirty |= DIRTY_IO;
            snprintf(trace_out, trace_cap, "DMAREAD sec=%u -> [0x%04X]", io[0x03], addr16);
            break;

        case 0x51: // DMAWRITE Rsec, Addr16
            io[0x02] = 0x02; // DMA_CMD = WRITE_SECTOR
            io[0x03] = cpu->r[arg1 & 7];
            io[0x04] = (uint8_t)(addr16 & 0xFF);
            io[0x05] = (uint8_t)((addr16 >> 8) & 0xFF);
            io[0x06] = 0x01; // DMA_STATUS = BUSY
            dirty |= DIRTY_IO;
            snprintf(trace_out, trace_cap, "DMAWRITE sec=%u <- [0x%04X]", io[0x03], addr16);
            break;

        default:
            cpu->status = STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unknown opcode 0x%02X", op);
            break;
    }

    return dirty;
}
