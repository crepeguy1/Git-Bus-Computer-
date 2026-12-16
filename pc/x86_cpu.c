#include "x86_cpu.h"

#include <stdio.h>
#include <string.h>

#define X86_ADDRESS_MASK 0xFFFFF

static uint16_t read_u16_le(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

static void write_u16_le(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

uint32_t x86_physical_address(uint16_t segment, uint16_t offset) {
    return (((uint32_t)segment << 4) + offset) & X86_ADDRESS_MASK;
}

void x86_cpu_reset(X86Cpu *cpu) {
    *cpu = (X86Cpu){0};
    cpu->cs = 0xFFFF;
    cpu->flags = 0x0002;
    cpu->status = X86_STATUS_RUNNING;
}

int x86_cpu_decode(X86Cpu *cpu, const uint8_t state[X86_CPU_STATE_SIZE]) {
    uint8_t status = state[36];
    if (status != X86_STATUS_RUNNING &&
        status != X86_STATUS_HALTED &&
        status != X86_STATUS_FAULT) {
        return 0;
    }

    cpu->ax = read_u16_le(state + 0);
    cpu->cx = read_u16_le(state + 2);
    cpu->dx = read_u16_le(state + 4);
    cpu->bx = read_u16_le(state + 6);
    cpu->sp = read_u16_le(state + 8);
    cpu->bp = read_u16_le(state + 10);
    cpu->si = read_u16_le(state + 12);
    cpu->di = read_u16_le(state + 14);
    cpu->cs = read_u16_le(state + 16);
    cpu->ds = read_u16_le(state + 18);
    cpu->ss = read_u16_le(state + 20);
    cpu->es = read_u16_le(state + 22);
    cpu->ip = read_u16_le(state + 24);
    cpu->flags = read_u16_le(state + 26);
    cpu->cycles = 0;
    for (uint8_t i = 0; i < 8; ++i) {
        cpu->cycles |= (uint64_t)state[28 + i] << (i * 8);
    }
    cpu->status = (X86Status)status;
    return 1;
}

void x86_cpu_encode(const X86Cpu *cpu, uint8_t state[X86_CPU_STATE_SIZE]) {
    memset(state, 0, X86_CPU_STATE_SIZE);
    write_u16_le(state + 0, cpu->ax);
    write_u16_le(state + 2, cpu->cx);
    write_u16_le(state + 4, cpu->dx);
    write_u16_le(state + 6, cpu->bx);
    write_u16_le(state + 8, cpu->sp);
    write_u16_le(state + 10, cpu->bp);
    write_u16_le(state + 12, cpu->si);
    write_u16_le(state + 14, cpu->di);
    write_u16_le(state + 16, cpu->cs);
    write_u16_le(state + 18, cpu->ds);
    write_u16_le(state + 20, cpu->ss);
    write_u16_le(state + 22, cpu->es);
    write_u16_le(state + 24, cpu->ip);
    write_u16_le(state + 26, cpu->flags);
    for (uint8_t i = 0; i < 8; ++i) {
        state[28 + i] = (uint8_t)(cpu->cycles >> (i * 8));
    }
    state[36] = (uint8_t)cpu->status;
}

static uint16_t *register16(X86Cpu *cpu, uint8_t index) {
    switch (index & 7) {
        case 0: return &cpu->ax;
        case 1: return &cpu->cx;
        case 2: return &cpu->dx;
        case 3: return &cpu->bx;
        case 4: return &cpu->sp;
        case 5: return &cpu->bp;
        case 6: return &cpu->si;
        default: return &cpu->di;
    }
}

static uint8_t fetch8(X86Cpu *cpu, const uint8_t *memory) {
    uint8_t value = memory[x86_physical_address(cpu->cs, cpu->ip)];
    cpu->ip = (uint16_t)(cpu->ip + 1);
    return value;
}

static uint16_t fetch16(X86Cpu *cpu, const uint8_t *memory) {
    uint16_t low = fetch8(cpu, memory);
    return (uint16_t)(low | ((uint16_t)fetch8(cpu, memory) << 8));
}

static void set_szp(X86Cpu *cpu, uint16_t result) {
    cpu->flags &= (uint16_t)~(X86_FLAG_SIGN | X86_FLAG_ZERO | X86_FLAG_PARITY);
    if (result == 0) cpu->flags |= X86_FLAG_ZERO;
    if (result & 0x8000) cpu->flags |= X86_FLAG_SIGN;

    uint8_t low = (uint8_t)result;
    uint8_t ones = 0;
    for (uint8_t bit = 0; bit < 8; ++bit) {
        ones += (low >> bit) & 1;
    }
    if ((ones & 1) == 0) cpu->flags |= X86_FLAG_PARITY;
}

static void add_ax_imm16(X86Cpu *cpu, uint16_t immediate) {
    uint16_t old = cpu->ax;
    uint32_t wide = (uint32_t)old + immediate;
    uint16_t result = (uint16_t)wide;

    cpu->flags &= (uint16_t)~(X86_FLAG_CARRY | X86_FLAG_AUX | X86_FLAG_OVERFLOW);
    if (wide > 0xFFFF) cpu->flags |= X86_FLAG_CARRY;
    if ((old ^ immediate ^ result) & 0x0010) cpu->flags |= X86_FLAG_AUX;
    if ((~(old ^ immediate) & (old ^ result)) & 0x8000) cpu->flags |= X86_FLAG_OVERFLOW;
    cpu->ax = result;
    set_szp(cpu, result);
}

static void sub_ax_imm16(X86Cpu *cpu, uint16_t immediate) {
    uint16_t old = cpu->ax;
    uint16_t result = (uint16_t)(old - immediate);

    cpu->flags &= (uint16_t)~(X86_FLAG_CARRY | X86_FLAG_AUX | X86_FLAG_OVERFLOW);
    if (old < immediate) cpu->flags |= X86_FLAG_CARRY;
    if ((old ^ immediate ^ result) & 0x0010) cpu->flags |= X86_FLAG_AUX;
    if (((old ^ immediate) & (old ^ result)) & 0x8000) cpu->flags |= X86_FLAG_OVERFLOW;
    cpu->ax = result;
    set_szp(cpu, result);
}

uint8_t x86_step(X86Cpu *cpu, uint8_t *memory, char *trace_out, uint32_t trace_cap) {
    if (cpu->status != X86_STATUS_RUNNING) {
        snprintf(trace_out, trace_cap, "IDLE (status=0x%02X)", cpu->status);
        return 0;
    }

    uint16_t instruction_ip = cpu->ip;
    uint8_t opcode = fetch8(cpu, memory);
    cpu->cycles++;

    if (opcode == 0x90) {
        snprintf(trace_out, trace_cap, "NOP");
    } else if (opcode == 0xF4) {
        cpu->status = X86_STATUS_HALTED;
        snprintf(trace_out, trace_cap, "HLT");
    } else if (opcode >= 0xB8 && opcode <= 0xBF) {
        uint16_t immediate = fetch16(cpu, memory);
        uint8_t index = opcode - 0xB8;
        *register16(cpu, index) = immediate;
        snprintf(trace_out, trace_cap, "MOV r%u, 0x%04X", index, immediate);
    } else if (opcode == 0x05) {
        uint16_t immediate = fetch16(cpu, memory);
        add_ax_imm16(cpu, immediate);
        snprintf(trace_out, trace_cap, "ADD AX, 0x%04X", immediate);
    } else if (opcode == 0x2D) {
        uint16_t immediate = fetch16(cpu, memory);
        sub_ax_imm16(cpu, immediate);
        snprintf(trace_out, trace_cap, "SUB AX, 0x%04X", immediate);
    } else if (opcode == 0xEB) {
        int8_t displacement = (int8_t)fetch8(cpu, memory);
        cpu->ip = (uint16_t)(cpu->ip + displacement);
        snprintf(trace_out, trace_cap, "JMP short %+d", displacement);
    } else if (opcode == 0xE9) {
        int16_t displacement = (int16_t)fetch16(cpu, memory);
        cpu->ip = (uint16_t)(cpu->ip + displacement);
        snprintf(trace_out, trace_cap, "JMP near %+d", displacement);
    } else if (opcode == 0xEA) {
        uint16_t offset = fetch16(cpu, memory);
        uint16_t segment = fetch16(cpu, memory);
        cpu->ip = offset;
        cpu->cs = segment;
        snprintf(trace_out, trace_cap, "JMP far %04X:%04X", segment, offset);
    } else {
        cpu->status = X86_STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: unsupported opcode 0x%02X at %04X:%04X",
                 opcode, cpu->cs, instruction_ip);
    }

    return 1;
}
