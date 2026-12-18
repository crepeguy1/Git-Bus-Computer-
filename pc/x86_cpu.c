#include "x86_cpu.h"

#include <stdio.h>
#include <string.h>

#define X86_ADDRESS_MASK 0xFFFFF

static uint16_t read_u16_le(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint32_t read_u32_le(const uint8_t *bytes) {
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

static void write_u16_le(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void write_u32_le(uint8_t *bytes, uint32_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

uint32_t x86_physical_address(uint16_t segment, uint16_t offset) {
    return (((uint32_t)segment << 4) + offset) & X86_ADDRESS_MASK;
}

void x86_cpu_reset(X86Cpu *cpu) {
    *cpu = (X86Cpu){0};
    cpu->cs = 0xFFFF;
    cpu->flags = 0x0002;
    cpu->cr0 = 0x10;
    cpu->status = X86_STATUS_RUNNING;
}

int x86_cpu_decode(X86Cpu *cpu, const uint8_t *state, size_t state_size) {
    if (state_size != X86_CPU_LEGACY_STATE_SIZE &&
        state_size != X86_CPU_STATE_SIZE) {
        return 0;
    }

    uint8_t status = state[36];
    if (status != X86_STATUS_RUNNING &&
        status != X86_STATUS_HALTED &&
        status != X86_STATUS_HANDOFF &&
        status != X86_STATUS_DISK_REQUEST &&
        status != X86_STATUS_FAULT) {
        return 0;
    }

    x86_cpu_reset(cpu);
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
    if (state_size == X86_CPU_STATE_SIZE) {
        cpu->cr0 = read_u32_le(state + 40);
        cpu->gdtr_base = read_u32_le(state + 44);
        cpu->gdtr_limit = read_u16_le(state + 48);
        cpu->handoff_eip = read_u32_le(state + 50);
    }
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
    write_u32_le(state + 40, cpu->cr0);
    write_u32_le(state + 44, cpu->gdtr_base);
    write_u16_le(state + 48, cpu->gdtr_limit);
    write_u32_le(state + 50, cpu->handoff_eip);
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

static uint16_t *segment16(X86Cpu *cpu, uint8_t index) {
    switch (index & 3) {
        case 0: return &cpu->es;
        case 1: return &cpu->cs;
        case 2: return &cpu->ss;
        default: return &cpu->ds;
    }
}

static int condition_true(const X86Cpu *cpu, uint8_t condition) {
    int carry = (cpu->flags & X86_FLAG_CARRY) != 0;
    int parity = (cpu->flags & X86_FLAG_PARITY) != 0;
    int zero = (cpu->flags & X86_FLAG_ZERO) != 0;
    int sign = (cpu->flags & X86_FLAG_SIGN) != 0;
    int overflow = (cpu->flags & X86_FLAG_OVERFLOW) != 0;

    switch (condition & 0x0F) {
        case 0x0: return overflow;
        case 0x1: return !overflow;
        case 0x2: return carry;
        case 0x3: return !carry;
        case 0x4: return zero;
        case 0x5: return !zero;
        case 0x6: return carry || zero;
        case 0x7: return !carry && !zero;
        case 0x8: return sign;
        case 0x9: return !sign;
        case 0xA: return parity;
        case 0xB: return !parity;
        case 0xC: return sign != overflow;
        case 0xD: return sign == overflow;
        case 0xE: return zero || sign != overflow;
        default: return !zero && sign == overflow;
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

static uint32_t fetch32(X86Cpu *cpu, const uint8_t *memory) {
    uint16_t low = fetch16(cpu, memory);
    return (uint32_t)low | ((uint32_t)fetch16(cpu, memory) << 16);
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

static void set_ah(X86Cpu *cpu, uint8_t value) {
    cpu->ax = (uint16_t)((cpu->ax & 0x00FF) | ((uint16_t)value << 8));
}

static void set_al(X86Cpu *cpu, uint8_t value) {
    cpu->ax = (uint16_t)((cpu->ax & 0xFF00) | value);
}

static void bios_int13(
    X86Cpu *cpu,
    uint8_t *memory,
    const uint8_t *disk,
    size_t disk_size,
    char *trace_out,
    uint32_t trace_cap
) {
    uint8_t function = (uint8_t)(cpu->ax >> 8);
    uint8_t count = (uint8_t)cpu->ax;
    uint8_t sector = (uint8_t)cpu->cx & 0x3F;
    uint8_t head = (uint8_t)(cpu->dx >> 8);
    uint8_t drive = (uint8_t)cpu->dx;
    uint16_t cylinder = (cpu->cx >> 8) | (((uint8_t)cpu->cx & 0xC0u) << 2);
    uint8_t error = 0;

    if (function != 0x02 || count == 0 || count > 127) {
        error = 0x01;
    } else if (drive == 0x80) {
        cpu->status = X86_STATUS_DISK_REQUEST;
        snprintf(trace_out, trace_cap,
                 "BIOS INT 13h hard disk read pending from CHS %u/%u/%u",
                 cylinder, head, sector);
        return;
    } else if (drive != 0) {
        error = 0x01;
    } else if (cylinder >= 80 || head >= 2 || sector == 0 || sector > 18 ||
               count > 19 - sector) {
        error = 0x04;
    } else {
        size_t bytes = (size_t)count * X86_SECTOR_SIZE;
        size_t lba = ((size_t)cylinder * 2 + head) * 18 + sector - 1;
        size_t disk_offset = lba * X86_SECTOR_SIZE;
        uint32_t destination = x86_physical_address(cpu->es, cpu->bx);

        if ((uint32_t)cpu->bx + bytes > 0x10000u ||
            (uint64_t)destination + bytes > X86_MEMORY_SIZE) {
            error = 0x09;
        } else if (disk_offset > disk_size || bytes > disk_size - disk_offset) {
            error = 0x04;
        } else {
            memcpy(memory + destination, disk + disk_offset, bytes);
        }
    }

    if (error != 0) {
        cpu->flags |= X86_FLAG_CARRY;
        set_ah(cpu, error);
        set_al(cpu, 0);
        snprintf(trace_out, trace_cap, "BIOS INT 13h read failed (AH=0x%02X)", error);
        return;
    }

    cpu->flags &= (uint16_t)~X86_FLAG_CARRY;
    set_ah(cpu, 0);
    set_al(cpu, count);
    snprintf(trace_out, trace_cap, "BIOS INT 13h read %u sector(s) from CHS %u/%u/%u",
             count, cylinder, head, sector);
}

static int protected_code_target(
    const X86Cpu *cpu,
    const uint8_t *memory,
    uint16_t selector,
    uint32_t offset
) {
    uint32_t entry_offset = selector & 0xFFF8u;
    if ((selector & 0x4) != 0 || (selector & 0x3) != 0 ||
        entry_offset > cpu->gdtr_limit || cpu->gdtr_limit - entry_offset < 7) {
        return 0;
    }

    uint64_t address = (uint64_t)cpu->gdtr_base + entry_offset;
    if (address + 8 > X86_MEMORY_SIZE) {
        return 0;
    }
    const uint8_t *descriptor = memory + (size_t)address;
    uint32_t limit = read_u16_le(descriptor) |
                     ((uint32_t)(descriptor[6] & 0x0F) << 16);
    uint8_t access = descriptor[5];
    uint8_t flags = descriptor[6] & 0xF0;
    if ((flags & 0x80) != 0) {
        limit = (limit << 12) | 0xFFF;
    }

    return (access & 0x98) == 0x98 &&
           ((access >> 5) & 0x3) == 0 &&
           (access & 0x04) == 0 &&
           (flags & 0x40) != 0 &&
           (flags & 0x20) == 0 &&
           offset <= limit;
}

uint8_t x86_step(
    X86Cpu *cpu,
    uint8_t *memory,
    const uint8_t *disk,
    size_t disk_size,
    char *trace_out,
    uint32_t trace_cap
) {
    if (cpu->status != X86_STATUS_RUNNING) {
        snprintf(trace_out, trace_cap, "IDLE (status=0x%02X)", cpu->status);
        return 0;
    }

    uint16_t instruction_ip = cpu->ip;
    uint8_t opcode = fetch8(cpu, memory);
    cpu->cycles++;
    uint8_t operand32 = 0;
    if (opcode == 0x66) {
        operand32 = 1;
        opcode = fetch8(cpu, memory);
    }

    if (operand32 && opcode != 0xEA) {
        cpu->status = X86_STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: unsupported operand-size prefix at %04X:%04X",
                 cpu->cs, instruction_ip);
    } else if (opcode == 0x90) {
        snprintf(trace_out, trace_cap, "NOP");
    } else if (opcode == 0xF4) {
        cpu->status = X86_STATUS_HALTED;
        snprintf(trace_out, trace_cap, "HLT");
    } else if (opcode >= 0xB8 && opcode <= 0xBF) {
        uint16_t immediate = fetch16(cpu, memory);
        uint8_t index = opcode - 0xB8;
        *register16(cpu, index) = immediate;
        snprintf(trace_out, trace_cap, "MOV r%u, 0x%04X", index, immediate);
    } else if (opcode == 0x8E) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t segment = (modrm >> 3) & 7;
        uint8_t mod = modrm >> 6;
        uint8_t source = modrm & 7;
        if (mod != 3 || segment == 1 || segment >= 4) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported MOV to segment register");
            return 1;
        }
        *segment16(cpu, segment) = *register16(cpu, source);
        snprintf(trace_out, trace_cap, "MOV Sreg%u, r%u", segment, source);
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
    } else if (opcode >= 0x70 && opcode <= 0x7F) {
        int8_t displacement = (int8_t)fetch8(cpu, memory);
        if (condition_true(cpu, opcode & 0x0F)) {
            cpu->ip = (uint16_t)(cpu->ip + displacement);
        }
        snprintf(trace_out, trace_cap, "Jcc %X %+d", opcode & 0x0F, displacement);
    } else if (opcode == 0xCD) {
        uint8_t vector = fetch8(cpu, memory);
        if (vector != 0x13) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported software interrupt 0x%02X",
                     vector);
            return 1;
        }
        bios_int13(cpu, memory, disk, disk_size, trace_out, trace_cap);
    } else if (opcode == 0x0F) {
        uint8_t second_opcode = fetch8(cpu, memory);
        if (second_opcode == 0x01) {
            uint8_t modrm = fetch8(cpu, memory);
            if (modrm != 0x16) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: unsupported LGDT addressing mode");
                return 1;
            }
            uint16_t offset = fetch16(cpu, memory);
            uint32_t address = x86_physical_address(cpu->ds, offset);
            if ((uint64_t)address + 5 > X86_MEMORY_SIZE) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: LGDT operand out of bounds");
                return 1;
            }
            cpu->gdtr_limit = read_u16_le(memory + address);
            cpu->gdtr_base = (uint32_t)memory[address + 2] |
                             ((uint32_t)memory[address + 3] << 8) |
                             ((uint32_t)memory[address + 4] << 16);
            snprintf(trace_out, trace_cap, "LGDT [%04X:%04X]", cpu->ds, offset);
        } else if (second_opcode == 0x22) {
            uint8_t modrm = fetch8(cpu, memory);
            if (modrm != 0xC0) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: unsupported MOV to control register");
                return 1;
            }
            cpu->cr0 = cpu->ax;
            snprintf(trace_out, trace_cap, "MOV CR0, AX");
        } else {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported opcode 0x0F 0x%02X",
                     second_opcode);
        }
    } else if (opcode == 0xEA) {
        uint32_t offset = operand32 ? fetch32(cpu, memory) : fetch16(cpu, memory);
        uint16_t segment = fetch16(cpu, memory);
        if ((cpu->cr0 & X86_CR0_PE) != 0) {
            if (!protected_code_target(cpu, memory, segment, offset)) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: invalid protected-mode code selector 0x%04X",
                         segment);
                return 1;
            }
            cpu->cs = segment;
            cpu->ip = (uint16_t)offset;
            cpu->handoff_eip = offset;
            cpu->status = X86_STATUS_HANDOFF;
            snprintf(trace_out, trace_cap, "PROTECTED-MODE HANDOFF %04X:%08X", segment, offset);
        } else {
            cpu->ip = (uint16_t)offset;
            cpu->cs = segment;
            snprintf(trace_out, trace_cap, "JMP far %04X:%04X", segment, (uint16_t)offset);
        }
    } else {
        cpu->status = X86_STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: unsupported opcode 0x%02X at %04X:%04X",
                 opcode, cpu->cs, instruction_ip);
    }

    return 1;
}
