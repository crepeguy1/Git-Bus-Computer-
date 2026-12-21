/* Implements the experimental protected-mode 32-bit x86 instruction subset. */
#include "ia32_cpu.h"

#include <stdio.h>
#include <string.h>

static uint32_t read_u32_le(const uint8_t *bytes) {
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

static uint16_t read_u16_le(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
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

static uint64_t read_u64_le(const uint8_t *bytes) {
    uint64_t value = 0;
    for (uint8_t i = 0; i < 8; ++i) {
        value |= (uint64_t)bytes[i] << (i * 8);
    }
    return value;
}

static void write_u64_le(uint8_t *bytes, uint64_t value) {
    for (uint8_t i = 0; i < 8; ++i) {
        bytes[i] = (uint8_t)(value >> (i * 8));
    }
}

void ia32_cpu_reset(IA32Cpu *cpu) {
    *cpu = (IA32Cpu){0};
    cpu->eflags = 0x00000002;
    cpu->cr0 = 0x00000010;
    cpu->status = IA32_STATUS_RUNNING;
    for (uint8_t i = 0; i < IA32_SEG_COUNT; ++i) {
        cpu->segments[i].limit = UINT32_MAX;
        cpu->segments[i].access = i == IA32_SEG_CS ? 0x9B : 0x93;
        cpu->segments[i].flags = 0xC0;
    }
}

int ia32_cpu_decode(IA32Cpu *cpu, const uint8_t *state, size_t state_size) {
    if (state_size != IA32_CPU_LEGACY_STATE_SIZE &&
        state_size != IA32_CPU_STATE_SIZE) {
        return 0;
    }

    /* The byte offsets here are the Git-stored CPU format; encode must match them. */
    uint8_t status = state[48];
    if (status != IA32_STATUS_RUNNING &&
        status != IA32_STATUS_HALTED &&
        status != IA32_STATUS_FAULT) {
        return 0;
    }

    ia32_cpu_reset(cpu);
    for (uint8_t i = 0; i < 8; ++i) {
        cpu->regs[i] = read_u32_le(state + (i * 4));
    }
    cpu->eip = read_u32_le(state + 32);
    cpu->eflags = read_u32_le(state + 36);
    cpu->cycles = read_u64_le(state + 40);
    cpu->status = (IA32Status)status;
    if (state_size == IA32_CPU_STATE_SIZE) {
        cpu->cr0 = read_u32_le(state + 56);
        cpu->gdtr_base = read_u32_le(state + 60);
        cpu->gdtr_limit = read_u16_le(state + 64);
        size_t offset = 66;
        for (uint8_t i = 0; i < IA32_SEG_COUNT; ++i) {
            IA32Segment *segment = &cpu->segments[i];
            segment->selector = read_u16_le(state + offset);
            segment->base = read_u32_le(state + offset + 2);
            segment->limit = read_u32_le(state + offset + 6);
            segment->access = state[offset + 10];
            segment->flags = state[offset + 11];
            offset += 12;
        }
    }
    return 1;
}

void ia32_cpu_encode(const IA32Cpu *cpu, uint8_t state[IA32_CPU_STATE_SIZE]) {
    memset(state, 0, IA32_CPU_STATE_SIZE);
    for (uint8_t i = 0; i < 8; ++i) {
        write_u32_le(state + (i * 4), cpu->regs[i]);
    }
    write_u32_le(state + 32, cpu->eip);
    write_u32_le(state + 36, cpu->eflags);
    write_u64_le(state + 40, cpu->cycles);
    state[48] = (uint8_t)cpu->status;
    write_u32_le(state + 56, cpu->cr0);
    write_u32_le(state + 60, cpu->gdtr_base);
    write_u16_le(state + 64, cpu->gdtr_limit);
    size_t offset = 66;
    for (uint8_t i = 0; i < IA32_SEG_COUNT; ++i) {
        const IA32Segment *segment = &cpu->segments[i];
        write_u16_le(state + offset, segment->selector);
        write_u32_le(state + offset + 2, segment->base);
        write_u32_le(state + offset + 6, segment->limit);
        state[offset + 10] = segment->access;
        state[offset + 11] = segment->flags;
        offset += 12;
    }
}

static int segment_linear_address(
    const IA32Cpu *cpu,
    uint8_t segment_index,
    uint32_t offset,
    uint32_t width,
    uint32_t *address
) {
    /* Protected mode checks the cached segment's bounds before adding its base. */
    uint64_t linear = offset;
    if ((cpu->cr0 & IA32_CR0_PE) != 0) {
        const IA32Segment *segment = &cpu->segments[segment_index];
        if ((segment->access & 0x80) == 0 ||
            offset > segment->limit ||
            width - 1 > segment->limit - offset ||
            (segment_index == IA32_SEG_CS && (segment->access & 0x08) == 0)) {
            return 0;
        }
        linear += segment->base;
    }
    if (linear > UINT32_MAX) {
        return 0;
    }
    *address = (uint32_t)linear;
    return 1;
}

static int fetch8(IA32Cpu *cpu, const uint8_t *memory, size_t memory_size, uint8_t *value) {
    uint32_t address;
    if (!segment_linear_address(cpu, IA32_SEG_CS, cpu->eip, 1, &address) ||
        (uint64_t)address >= memory_size) {
        return 0;
    }
    *value = memory[address];
    cpu->eip++;
    return 1;
}

static int fetch32(IA32Cpu *cpu, const uint8_t *memory, size_t memory_size, uint32_t *value) {
    uint8_t bytes[4];
    for (uint8_t i = 0; i < 4; ++i) {
        if (!fetch8(cpu, memory, memory_size, &bytes[i])) {
            return 0;
        }
    }
    *value = read_u32_le(bytes);
    return 1;
}

static int read_memory32(const uint8_t *memory, size_t memory_size, uint32_t address, uint32_t *value) {
    if ((uint64_t)address > memory_size || memory_size - address < 4) {
        return 0;
    }
    *value = read_u32_le(memory + address);
    return 1;
}

static int read_memory16(const uint8_t *memory, size_t memory_size, uint32_t address, uint16_t *value) {
    if ((uint64_t)address > memory_size || memory_size - address < 2) {
        return 0;
    }
    *value = read_u16_le(memory + address);
    return 1;
}

static int write_memory32(uint8_t *memory, size_t memory_size, uint32_t address, uint32_t value) {
    if ((uint64_t)address > memory_size || memory_size - address < 4) {
        return 0;
    }
    write_u32_le(memory + address, value);
    return 1;
}

typedef struct {
    uint8_t is_register;
    uint8_t reg;
    uint8_t segment;
    uint32_t offset;
    uint32_t address;
} IA32Operand;

static int decode_modrm(
    IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    uint32_t memory_width,
    uint8_t *reg,
    IA32Operand *rm
) {
    uint8_t modrm;
    if (!fetch8(cpu, memory, memory_size, &modrm)) {
        return 0;
    }

    uint8_t mod = modrm >> 6;
    *reg = (modrm >> 3) & 7;
    uint8_t rm_index = modrm & 7;
    rm->is_register = mod == 3;
    rm->reg = rm_index;
    rm->segment = IA32_SEG_DS;
    rm->offset = 0;
    rm->address = 0;
    if (rm->is_register) {
        return 1;
    }

    uint32_t address = 0;
    int has_base = 1;
    if (rm_index == 4) {
        uint8_t sib;
        if (!fetch8(cpu, memory, memory_size, &sib)) {
            return 0;
        }
        uint8_t scale = sib >> 6;
        uint8_t index = (sib >> 3) & 7;
        uint8_t base = sib & 7;
        if (index != 4) {
            address += cpu->regs[index] << scale;
        }
        if (mod == 0 && base == 5) {
            has_base = 0;
        } else {
            address += cpu->regs[base];
            if (base == 4 || base == 5) {
                rm->segment = IA32_SEG_SS;
            }
        }
    } else if (mod == 0 && rm_index == 5) {
        has_base = 0;
    } else {
        address = cpu->regs[rm_index];
        if (rm_index == 4 || rm_index == 5) {
            rm->segment = IA32_SEG_SS;
        }
    }

    if (mod == 0 && !has_base) {
        uint32_t displacement;
        if (!fetch32(cpu, memory, memory_size, &displacement)) {
            return 0;
        }
        address += displacement;
    } else if (mod == 1) {
        uint8_t raw_displacement;
        if (!fetch8(cpu, memory, memory_size, &raw_displacement)) {
            return 0;
        }
        int32_t displacement = raw_displacement < 0x80
            ? raw_displacement
            : (int32_t)raw_displacement - 0x100;
        address += (uint32_t)displacement;
    } else if (mod == 2) {
        uint32_t displacement;
        if (!fetch32(cpu, memory, memory_size, &displacement)) {
            return 0;
        }
        address += displacement;
    }

    rm->offset = address;
    return memory_width == 0 ||
           segment_linear_address(cpu, rm->segment, address, memory_width, &rm->address);
}

static int read_operand32(
    const IA32Operand *operand,
    const IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    uint32_t *value
) {
    if (operand->is_register) {
        *value = cpu->regs[operand->reg];
        return 1;
    }
    return read_memory32(memory, memory_size, operand->address, value);
}

static int write_operand32(
    const IA32Operand *operand,
    IA32Cpu *cpu,
    uint8_t *memory,
    size_t memory_size,
    uint32_t value
) {
    if (operand->is_register) {
        cpu->regs[operand->reg] = value;
        return 1;
    }
    return write_memory32(memory, memory_size, operand->address, value);
}

static void set_szp(IA32Cpu *cpu, uint32_t result) {
    cpu->eflags &= ~(IA32_FLAG_SIGN | IA32_FLAG_ZERO | IA32_FLAG_PARITY);
    if (result == 0) {
        cpu->eflags |= IA32_FLAG_ZERO;
    }
    if ((result & 0x80000000u) != 0) {
        cpu->eflags |= IA32_FLAG_SIGN;
    }

    uint8_t low = (uint8_t)result;
    uint8_t ones = 0;
    for (uint8_t bit = 0; bit < 8; ++bit) {
        ones += (low >> bit) & 1;
    }
    if ((ones & 1) == 0) {
        cpu->eflags |= IA32_FLAG_PARITY;
    }
}

static uint32_t alu_add(IA32Cpu *cpu, uint32_t left, uint32_t right) {
    uint64_t wide = (uint64_t)left + right;
    uint32_t result = (uint32_t)wide;

    cpu->eflags &= ~(IA32_FLAG_CARRY | IA32_FLAG_AUX | IA32_FLAG_OVERFLOW);
    if ((wide >> 32) != 0) {
        cpu->eflags |= IA32_FLAG_CARRY;
    }
    if (((left ^ right ^ result) & 0x10u) != 0) {
        cpu->eflags |= IA32_FLAG_AUX;
    }
    if (((~(left ^ right) & (left ^ result)) & 0x80000000u) != 0) {
        cpu->eflags |= IA32_FLAG_OVERFLOW;
    }
    set_szp(cpu, result);
    return result;
}

static uint32_t alu_sub(IA32Cpu *cpu, uint32_t left, uint32_t right) {
    uint32_t result = left - right;

    cpu->eflags &= ~(IA32_FLAG_CARRY | IA32_FLAG_AUX | IA32_FLAG_OVERFLOW);
    if (left < right) {
        cpu->eflags |= IA32_FLAG_CARRY;
    }
    if (((left ^ right ^ result) & 0x10u) != 0) {
        cpu->eflags |= IA32_FLAG_AUX;
    }
    if ((((left ^ right) & (left ^ result)) & 0x80000000u) != 0) {
        cpu->eflags |= IA32_FLAG_OVERFLOW;
    }
    set_szp(cpu, result);
    return result;
}

static uint32_t alu_logic(IA32Cpu *cpu, uint32_t result) {
    cpu->eflags &= ~(IA32_FLAG_CARRY | IA32_FLAG_AUX | IA32_FLAG_OVERFLOW);
    set_szp(cpu, result);
    return result;
}

static int condition_true(const IA32Cpu *cpu, uint8_t condition) {
    int carry = (cpu->eflags & IA32_FLAG_CARRY) != 0;
    int parity = (cpu->eflags & IA32_FLAG_PARITY) != 0;
    int zero = (cpu->eflags & IA32_FLAG_ZERO) != 0;
    int sign = (cpu->eflags & IA32_FLAG_SIGN) != 0;
    int overflow = (cpu->eflags & IA32_FLAG_OVERFLOW) != 0;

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

static int push32(
    IA32Cpu *cpu,
    uint8_t *memory,
    size_t memory_size,
    uint32_t value
) {
    uint32_t new_esp = cpu->regs[4] - 4;
    uint32_t address;
    if (!segment_linear_address(cpu, IA32_SEG_SS, new_esp, 4, &address) ||
        !write_memory32(memory, memory_size, address, value)) {
        return 0;
    }
    cpu->regs[4] = new_esp;
    return 1;
}

static int pop32(
    IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    uint32_t *value
) {
    uint32_t address;
    if (!segment_linear_address(cpu, IA32_SEG_SS, cpu->regs[4], 4, &address) ||
        !read_memory32(memory, memory_size, address, value)) {
        return 0;
    }
    cpu->regs[4] += 4;
    return 1;
}

static int fetch_relative32(
    IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    int32_t *displacement
) {
    uint32_t raw;
    if (!fetch32(cpu, memory, memory_size, &raw)) {
        return 0;
    }
    int64_t signed_value = (raw & 0x80000000u) != 0
        ? (int64_t)raw - 0x100000000LL
        : raw;
    *displacement = (int32_t)signed_value;
    return 1;
}

static void relative_jump(IA32Cpu *cpu, int32_t displacement) {
    cpu->eip += (uint32_t)displacement;
}

static int read_gdt_segment(
    const IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    uint16_t selector,
    IA32Segment *segment
) {
    uint32_t entry_offset = selector & 0xFFF8u;
    if ((selector & 0x4) != 0 ||
        entry_offset > cpu->gdtr_limit ||
        cpu->gdtr_limit - entry_offset < 7) {
        return 0;
    }

    uint64_t entry_address = (uint64_t)cpu->gdtr_base + entry_offset;
    if (entry_address > UINT32_MAX ||
        entry_address + 8 > memory_size) {
        return 0;
    }

    const uint8_t *descriptor = memory + (size_t)entry_address;
    uint32_t limit = read_u16_le(descriptor) |
                     ((uint32_t)(descriptor[6] & 0x0F) << 16);
    uint32_t base = (uint32_t)descriptor[2] |
                    ((uint32_t)descriptor[3] << 8) |
                    ((uint32_t)descriptor[4] << 16) |
                    ((uint32_t)descriptor[7] << 24);
    uint8_t flags = descriptor[6] & 0xF0;
    if ((flags & 0x80) != 0) {
        limit = (limit << 12) | 0xFFF;
    }

    *segment = (IA32Segment){
        .selector = selector,
        .base = base,
        .limit = limit,
        .access = descriptor[5],
        .flags = flags
    };
    return 1;
}

static int load_data_segment(
    IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    uint8_t segment_index,
    uint16_t selector
) {
    IA32Segment *target = &cpu->segments[segment_index];
    if ((cpu->cr0 & IA32_CR0_PE) == 0) {
        target->selector = selector;
        target->base = 0;
        target->limit = UINT32_MAX;
        target->access = segment_index == IA32_SEG_CS ? 0x9B : 0x93;
        target->flags = 0xC0;
        return 1;
    }

    if ((selector & 0xFFFC) == 0) {
        if (segment_index == IA32_SEG_SS) {
            return 0;
        }
        *target = (IA32Segment){.selector = selector};
        return 1;
    }

    IA32Segment descriptor;
    if ((selector & 0x3) != 0 ||
        !read_gdt_segment(cpu, memory, memory_size, selector, &descriptor) ||
        (descriptor.access & 0x90) != 0x90 ||
        ((descriptor.access >> 5) & 0x3) != 0 ||
        (descriptor.flags & 0x40) == 0) {
        return 0;
    }

    uint8_t type = descriptor.access & 0x0F;
    int is_code = (type & 0x08) != 0;
    if ((is_code && ((type & 0x04) != 0 || (type & 0x02) == 0)) ||
        (!is_code && (type & 0x04) != 0)) {
        return 0;
    }
    if (segment_index == IA32_SEG_SS) {
        if (is_code || (type & 0x02) == 0) {
            return 0;
        }
    }

    *target = descriptor;
    return 1;
}

static int load_code_segment(
    IA32Cpu *cpu,
    const uint8_t *memory,
    size_t memory_size,
    uint16_t selector,
    uint32_t offset
) {
    IA32Segment descriptor;
    if ((cpu->cr0 & IA32_CR0_PE) == 0) {
        cpu->segments[IA32_SEG_CS].selector = selector;
        cpu->segments[IA32_SEG_CS].base = 0;
        cpu->segments[IA32_SEG_CS].limit = UINT32_MAX;
        cpu->eip = offset;
        return 1;
    }

    if ((selector & 0xFFFC) == 0 ||
        (selector & 0x3) != 0 ||
        !read_gdt_segment(cpu, memory, memory_size, selector, &descriptor) ||
        (descriptor.access & 0x98) != 0x98 ||
        ((descriptor.access >> 5) & 0x3) != 0 ||
        (descriptor.access & 0x08) == 0 ||
        (descriptor.flags & 0x40) == 0 ||
        (descriptor.flags & 0x20) != 0 ||
        (descriptor.access & 0x04) != 0 ||
        offset > descriptor.limit) {
        return 0;
    }

    cpu->segments[IA32_SEG_CS] = descriptor;
    cpu->eip = offset;
    return 1;
}

uint8_t ia32_step(
    IA32Cpu *cpu,
    uint8_t *memory,
    size_t memory_size,
    char *trace_out,
    uint32_t trace_cap
) {
    /* Execute one 32-bit instruction; invalid memory or unsupported opcodes fault. */
    if (cpu->status != IA32_STATUS_RUNNING) {
        snprintf(trace_out, trace_cap, "IDLE (status=0x%02X)", (unsigned)cpu->status);
        return 0;
    }

    uint32_t instruction_eip = cpu->eip;
    uint8_t opcode;
    if (!fetch8(cpu, memory, memory_size, &opcode)) {
        cpu->status = IA32_STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: instruction fetch out of bounds at 0x%08X",
                 instruction_eip);
        return 1;
    }
    cpu->cycles++;

    if (opcode == 0x90) {
        snprintf(trace_out, trace_cap, "NOP");
    } else if (opcode == 0xFA) {
        cpu->eflags &= ~IA32_FLAG_INTERRUPT;
        snprintf(trace_out, trace_cap, "CLI");
    } else if (opcode == 0xFB) {
        cpu->eflags |= IA32_FLAG_INTERRUPT;
        snprintf(trace_out, trace_cap, "STI");
    } else if (opcode == 0xFC) {
        cpu->eflags &= ~IA32_FLAG_DIRECTION;
        snprintf(trace_out, trace_cap, "CLD");
    } else if (opcode == 0xFD) {
        cpu->eflags |= IA32_FLAG_DIRECTION;
        snprintf(trace_out, trace_cap, "STD");
    } else if (opcode == 0x98) {
        cpu->regs[0] = (uint32_t)(int32_t)(int16_t)(uint16_t)cpu->regs[0];
        snprintf(trace_out, trace_cap, "CWDE");
    } else if (opcode == 0x99) {
        cpu->regs[2] = (cpu->regs[0] & 0x80000000u) != 0 ? UINT32_MAX : 0;
        snprintf(trace_out, trace_cap, "CDQ");
    } else if (opcode == 0xF4) {
        cpu->status = IA32_STATUS_HALTED;
        snprintf(trace_out, trace_cap, "HLT");
    } else if (opcode >= 0xB8 && opcode <= 0xBF) {
        uint32_t immediate;
        if (!fetch32(cpu, memory, memory_size, &immediate)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated MOV immediate at 0x%08X",
                     instruction_eip);
            return 1;
        }
        uint8_t reg = opcode - 0xB8;
        cpu->regs[reg] = immediate;
        snprintf(trace_out, trace_cap, "MOV r%u, 0x%08X", reg, immediate);
    } else if (opcode == 0x05 || opcode == 0x2D) {
        uint32_t immediate;
        if (!fetch32(cpu, memory, memory_size, &immediate)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated arithmetic immediate at 0x%08X",
                     instruction_eip);
            return 1;
        }
        if (opcode == 0x05) {
            cpu->regs[0] = alu_add(cpu, cpu->regs[0], immediate);
            snprintf(trace_out, trace_cap, "ADD EAX, 0x%08X", immediate);
        } else {
            cpu->regs[0] = alu_sub(cpu, cpu->regs[0], immediate);
            snprintf(trace_out, trace_cap, "SUB EAX, 0x%08X", immediate);
        }
    } else if (opcode == 0xA1 || opcode == 0xA3) {
        uint32_t address;
        if (!fetch32(cpu, memory, memory_size, &address)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated memory operand at 0x%08X",
                     instruction_eip);
            return 1;
        }
        uint32_t linear_address;
        if (!segment_linear_address(cpu, IA32_SEG_DS, address, 4, &linear_address)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: data segment limit violation at 0x%08X",
                     address);
            return 1;
        }
        if (opcode == 0xA1) {
            if (!read_memory32(memory, memory_size, linear_address, &cpu->regs[0])) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: memory read out of bounds at 0x%08X",
                         address);
                return 1;
            }
            snprintf(trace_out, trace_cap, "MOV EAX, [0x%08X]", address);
        } else {
            if (!write_memory32(memory, memory_size, linear_address, cpu->regs[0])) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: memory write out of bounds at 0x%08X",
                         address);
                return 1;
            }
            snprintf(trace_out, trace_cap, "MOV [0x%08X], EAX", address);
        }
    } else if (opcode == 0x8E) {
        static const uint8_t segment_map[] = {
            IA32_SEG_ES, IA32_SEG_CS, IA32_SEG_SS,
            IA32_SEG_DS, IA32_SEG_FS, IA32_SEG_GS
        };
        uint8_t segment_register;
        IA32Operand rm = {0};
        if (!decode_modrm(cpu, memory, memory_size, 2, &segment_register, &rm) ||
            segment_register == 1 || segment_register >= sizeof(segment_map)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: invalid MOV to segment register");
            return 1;
        }
        uint8_t segment_index = segment_map[segment_register];

        uint16_t selector;
        if (rm.is_register) {
            selector = (uint16_t)cpu->regs[rm.reg];
        } else {
            uint32_t address;
            if (!segment_linear_address(cpu, rm.segment, rm.offset, 2, &address) ||
                !read_memory16(memory, memory_size, address, &selector)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: segment selector read failed");
                return 1;
            }
        }
        if (!load_data_segment(cpu, memory, memory_size, segment_index, selector)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: invalid or unsupported segment selector 0x%04X",
                     selector);
            return 1;
        }
        snprintf(trace_out, trace_cap, "MOV segment[%u], 0x%04X", segment_index, selector);
    } else if (opcode == 0x89 || opcode == 0x8B || opcode == 0x01 ||
               opcode == 0x03 || opcode == 0x29 || opcode == 0x2B ||
               opcode == 0x31 || opcode == 0x33 || opcode == 0x39 ||
               opcode == 0x3B || opcode == 0x85 || opcode == 0x8D) {
        uint8_t reg_index;
        IA32Operand rm = {0};
        if (!decode_modrm(cpu, memory, memory_size, opcode == 0x8D ? 0 : 4,
                          &reg_index, &rm)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated ModR/M operand at 0x%08X",
                     instruction_eip);
            return 1;
        }

        uint32_t rm_value = 0;
        if (opcode != 0x89 && opcode != 0x8D &&
            !read_operand32(&rm, cpu, memory, memory_size, &rm_value)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: memory read out of bounds at 0x%08X",
                     rm.address);
            return 1;
        }

        uint32_t reg_value = cpu->regs[reg_index];
        uint32_t result;
        int ok = 1;
        switch (opcode) {
            case 0x89:
                ok = write_operand32(&rm, cpu, memory, memory_size, reg_value);
                break;
            case 0x8B:
                cpu->regs[reg_index] = rm_value;
                break;
            case 0x8D:
                if (rm.is_register) {
                    cpu->status = IA32_STATUS_FAULT;
                    snprintf(trace_out, trace_cap, "FAULT: LEA requires a memory operand");
                    return 1;
                }
                cpu->regs[reg_index] = rm.offset;
                break;
            case 0x01:
                result = alu_add(cpu, rm_value, reg_value);
                ok = write_operand32(&rm, cpu, memory, memory_size, result);
                break;
            case 0x03:
                cpu->regs[reg_index] = alu_add(cpu, reg_value, rm_value);
                break;
            case 0x29:
                result = alu_sub(cpu, rm_value, reg_value);
                ok = write_operand32(&rm, cpu, memory, memory_size, result);
                break;
            case 0x2B:
                cpu->regs[reg_index] = alu_sub(cpu, reg_value, rm_value);
                break;
            case 0x31:
                result = alu_logic(cpu, rm_value ^ reg_value);
                ok = write_operand32(&rm, cpu, memory, memory_size, result);
                break;
            case 0x33:
                cpu->regs[reg_index] = alu_logic(cpu, reg_value ^ rm_value);
                break;
            case 0x39:
                (void)alu_sub(cpu, rm_value, reg_value);
                break;
            case 0x3B:
                (void)alu_sub(cpu, reg_value, rm_value);
                break;
            case 0x85:
                (void)alu_logic(cpu, rm_value & reg_value);
                break;
            default:
                break;
        }
        if (!ok) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: memory write out of bounds at 0x%08X",
                     rm.address);
            return 1;
        }
        snprintf(trace_out, trace_cap, "x86 opcode 0x%02X ModR/M", opcode);
    } else if (opcode == 0x81 || opcode == 0x83 || opcode == 0xC7) {
        uint8_t operation;
        IA32Operand rm = {0};
        if (!decode_modrm(cpu, memory, memory_size, 4, &operation, &rm)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated immediate ModR/M operand");
            return 1;
        }

        uint32_t immediate;
        if (opcode == 0x83) {
            uint8_t raw;
            if (!fetch8(cpu, memory, memory_size, &raw)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: truncated signed immediate");
                return 1;
            }
            int32_t signed_value = raw < 0x80 ? raw : (int32_t)raw - 0x100;
            immediate = (uint32_t)signed_value;
        } else if (!fetch32(cpu, memory, memory_size, &immediate)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated 32-bit immediate");
            return 1;
        }

        if (opcode == 0xC7) {
            if (operation != 0) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: unsupported MOV immediate group /%u",
                         operation);
                return 1;
            }
            if (!write_operand32(&rm, cpu, memory, memory_size, immediate)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: memory write out of bounds at 0x%08X",
                         rm.address);
                return 1;
            }
        } else {
            uint32_t rm_value;
            if (!read_operand32(&rm, cpu, memory, memory_size, &rm_value)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: memory read out of bounds at 0x%08X",
                         rm.address);
                return 1;
            }
            uint32_t result;
            int store_result = 1;
            if (operation == 0) {
                result = alu_add(cpu, rm_value, immediate);
            } else if (operation == 1) {
                result = alu_logic(cpu, rm_value | immediate);
            } else if (operation == 4) {
                result = alu_logic(cpu, rm_value & immediate);
            } else if (operation == 5) {
                result = alu_sub(cpu, rm_value, immediate);
            } else if (operation == 6) {
                result = alu_logic(cpu, rm_value ^ immediate);
            } else if (operation == 7) {
                (void)alu_sub(cpu, rm_value, immediate);
                store_result = 0;
                result = 0;
            } else {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: unsupported arithmetic group /%u",
                         operation);
                return 1;
            }
            if (store_result &&
                !write_operand32(&rm, cpu, memory, memory_size, result)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: memory write out of bounds at 0x%08X",
                         rm.address);
                return 1;
            }
        }
        snprintf(trace_out, trace_cap, "x86 opcode 0x%02X immediate group /%u",
                 opcode, operation);
    } else if (opcode >= 0x40 && opcode <= 0x4F) {
        uint8_t reg = opcode & 7;
        uint32_t old_carry = cpu->eflags & IA32_FLAG_CARRY;
        uint32_t value = opcode < 0x48
            ? alu_add(cpu, cpu->regs[reg], 1)
            : alu_sub(cpu, cpu->regs[reg], 1);
        cpu->eflags = (cpu->eflags & ~IA32_FLAG_CARRY) | old_carry;
        cpu->regs[reg] = value;
        snprintf(trace_out, trace_cap, "%s r%u", opcode < 0x48 ? "INC" : "DEC", reg);
    } else if (opcode >= 0x50 && opcode <= 0x57) {
        uint8_t reg = opcode & 7;
        if (!push32(cpu, memory, memory_size, cpu->regs[reg])) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack write out of bounds");
            return 1;
        }
        snprintf(trace_out, trace_cap, "PUSH r%u", reg);
    } else if (opcode >= 0x58 && opcode <= 0x5F) {
        uint8_t reg = opcode & 7;
        uint32_t value;
        if (!pop32(cpu, memory, memory_size, &value)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack read out of bounds");
            return 1;
        }
        cpu->regs[reg] = value;
        snprintf(trace_out, trace_cap, "POP r%u", reg);
    } else if (opcode == 0x68 || opcode == 0x6A) {
        uint32_t value;
        if (opcode == 0x68) {
            if (!fetch32(cpu, memory, memory_size, &value)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: truncated PUSH immediate");
                return 1;
            }
        } else {
            uint8_t raw;
            if (!fetch8(cpu, memory, memory_size, &raw)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: truncated signed PUSH immediate");
                return 1;
            }
            int32_t signed_value = raw < 0x80 ? raw : (int32_t)raw - 0x100;
            value = (uint32_t)signed_value;
        }
        if (!push32(cpu, memory, memory_size, value)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack write out of bounds");
            return 1;
        }
        snprintf(trace_out, trace_cap, "PUSH 0x%08X", value);
    } else if (opcode == 0x9C) {
        if (!push32(cpu, memory, memory_size, cpu->eflags)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack write out of bounds");
            return 1;
        }
        snprintf(trace_out, trace_cap, "PUSHFD");
    } else if (opcode == 0x9D) {
        uint32_t value;
        if (!pop32(cpu, memory, memory_size, &value)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack read out of bounds");
            return 1;
        }
        cpu->eflags = value | 0x00000002;
        snprintf(trace_out, trace_cap, "POPFD");
    } else if (opcode == 0xC9) {
        cpu->regs[4] = cpu->regs[5];
        if (!pop32(cpu, memory, memory_size, &cpu->regs[5])) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack read out of bounds");
            return 1;
        }
        snprintf(trace_out, trace_cap, "LEAVE");
    } else if (opcode == 0xC3) {
        if (!pop32(cpu, memory, memory_size, &cpu->eip)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack read out of bounds");
            return 1;
        }
        snprintf(trace_out, trace_cap, "RET");
    } else if (opcode == 0xE8) {
        int32_t displacement;
        if (!fetch_relative32(cpu, memory, memory_size, &displacement)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated CALL displacement");
            return 1;
        }
        uint32_t return_eip = cpu->eip;
        if (!push32(cpu, memory, memory_size, return_eip)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: stack write out of bounds");
            return 1;
        }
        relative_jump(cpu, displacement);
        snprintf(trace_out, trace_cap, "CALL %+d", displacement);
    } else if (opcode >= 0x70 && opcode <= 0x7F) {
        uint8_t raw_displacement;
        if (!fetch8(cpu, memory, memory_size, &raw_displacement)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated conditional jump");
            return 1;
        }
        int32_t displacement = raw_displacement < 0x80
            ? raw_displacement
            : (int32_t)raw_displacement - 0x100;
        if (condition_true(cpu, opcode & 0x0F)) {
            relative_jump(cpu, displacement);
        }
        snprintf(trace_out, trace_cap, "Jcc %X %+d", opcode & 0x0F, displacement);
    } else if (opcode == 0x0F) {
        uint8_t second_opcode;
        if (!fetch8(cpu, memory, memory_size, &second_opcode)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated 0F opcode");
            return 1;
        }
        if (second_opcode == 0x01) {
            uint8_t operation;
            IA32Operand rm = {0};
            if (!decode_modrm(cpu, memory, memory_size, 6, &operation, &rm) ||
                operation != 2 || rm.is_register) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: unsupported 0F 01 system operand");
                return 1;
            }
            uint32_t address;
            if (!segment_linear_address(cpu, rm.segment, rm.offset, 6, &address) ||
                (uint64_t)address > memory_size || memory_size - address < 6) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: LGDT operand out of bounds");
                return 1;
            }
            cpu->gdtr_limit = read_u16_le(memory + address);
            cpu->gdtr_base = read_u32_le(memory + address + 2);
            snprintf(trace_out, trace_cap, "LGDT [0x%08X]", rm.offset);
        } else if (second_opcode == 0x20 || second_opcode == 0x22) {
            uint8_t control_register;
            IA32Operand rm = {0};
            if (!decode_modrm(cpu, memory, memory_size, 0, &control_register, &rm) ||
                !rm.is_register || control_register != 0) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: unsupported control-register operand");
                return 1;
            }
            if (second_opcode == 0x20) {
                cpu->regs[rm.reg] = cpu->cr0;
                snprintf(trace_out, trace_cap, "MOV r%u, CR0", rm.reg);
            } else {
                uint32_t value = cpu->regs[rm.reg];
                if ((value & IA32_CR0_PG) != 0) {
                    cpu->status = IA32_STATUS_FAULT;
                    snprintf(trace_out, trace_cap, "FAULT: paging is not implemented");
                    return 1;
                }
                cpu->cr0 = value;
                snprintf(trace_out, trace_cap, "MOV CR0, r%u", rm.reg);
            }
        } else if (second_opcode >= 0x80 && second_opcode <= 0x8F) {
            int32_t displacement;
            if (!fetch_relative32(cpu, memory, memory_size, &displacement)) {
                cpu->status = IA32_STATUS_FAULT;
                snprintf(trace_out, trace_cap, "FAULT: truncated near conditional jump");
                return 1;
            }
            if (condition_true(cpu, second_opcode & 0x0F)) {
                relative_jump(cpu, displacement);
            }
            snprintf(trace_out, trace_cap, "Jcc near %X %+d",
                     second_opcode & 0x0F, displacement);
        } else {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported 0F opcode 0x%02X",
                     second_opcode);
            return 1;
        }
    } else if (opcode == 0xEA) {
        uint32_t offset;
        uint8_t selector_bytes[2];
        if (!fetch32(cpu, memory, memory_size, &offset) ||
            !fetch8(cpu, memory, memory_size, &selector_bytes[0]) ||
            !fetch8(cpu, memory, memory_size, &selector_bytes[1])) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated far jump");
            return 1;
        }
        uint16_t selector = read_u16_le(selector_bytes);
        if (!load_code_segment(cpu, memory, memory_size, selector, offset)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: invalid protected-mode code selector 0x%04X",
                     selector);
            return 1;
        }
        snprintf(trace_out, trace_cap, "JMP far 0x%04X:0x%08X", selector, offset);
    } else if (opcode == 0xEB) {
        uint8_t raw_displacement;
        if (!fetch8(cpu, memory, memory_size, &raw_displacement)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated short jump at 0x%08X",
                     instruction_eip);
            return 1;
        }
        int32_t displacement = raw_displacement < 0x80
            ? raw_displacement
            : (int32_t)raw_displacement - 0x100;
        cpu->eip += (uint32_t)displacement;
        snprintf(trace_out, trace_cap, "JMP short %+d", displacement);
    } else if (opcode == 0xE9) {
        uint32_t raw_displacement;
        if (!fetch32(cpu, memory, memory_size, &raw_displacement)) {
            cpu->status = IA32_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: truncated near jump at 0x%08X",
                     instruction_eip);
            return 1;
        }
        int64_t displacement = (raw_displacement & 0x80000000u) != 0
            ? (int64_t)raw_displacement - 0x100000000LL
            : raw_displacement;
        cpu->eip += (uint32_t)displacement;
        snprintf(trace_out, trace_cap, "JMP near %+lld", (long long)displacement);
    } else {
        cpu->status = IA32_STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: unsupported opcode 0x%02X at 0x%08X",
                 opcode, instruction_eip);
    }

    return 1;
}
