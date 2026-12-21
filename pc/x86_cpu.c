/* Implements a bounded real-mode x86 subset; unsupported instructions fault. */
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

static void push16(X86Cpu *cpu, uint8_t *memory, uint16_t value) {
    cpu->sp = (uint16_t)(cpu->sp - 2);
    write_u16_le(
        memory + x86_physical_address(cpu->ss, cpu->sp),
        value
    );
}

static uint16_t pop16(X86Cpu *cpu, const uint8_t *memory) {
    uint16_t value = read_u16_le(
        memory + x86_physical_address(cpu->ss, cpu->sp)
    );
    cpu->sp = (uint16_t)(cpu->sp + 2);
    return value;
}

uint32_t x86_physical_address(uint16_t segment, uint16_t offset) {
    /* Real-mode addresses combine CS-like segments and offsets, then wrap at 1 MiB. */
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
    /* These offsets are the persistent pc-cpu.bin format; keep encode in sync. */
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

static uint16_t register16_value(const X86Cpu *cpu, uint8_t index) {
    switch (index & 7) {
        case 0: return cpu->ax;
        case 1: return cpu->cx;
        case 2: return cpu->dx;
        case 3: return cpu->bx;
        case 4: return cpu->sp;
        case 5: return cpu->bp;
        case 6: return cpu->si;
        default: return cpu->di;
    }
}

static uint8_t register8_value(const X86Cpu *cpu, uint8_t index) {
    uint16_t value;
    switch (index & 7) {
        case 0: value = cpu->ax; break;
        case 1: value = cpu->cx; break;
        case 2: value = cpu->dx; break;
        case 3: value = cpu->bx; break;
        case 4: value = cpu->ax >> 8; break;
        case 5: value = cpu->cx >> 8; break;
        case 6: value = cpu->dx >> 8; break;
        default: value = cpu->bx >> 8; break;
    }
    return (uint8_t)value;
}

static void set_register8(X86Cpu *cpu, uint8_t index, uint8_t value) {
    uint16_t *word;
    int high_byte = 0;
    switch (index & 7) {
        case 0: word = &cpu->ax; break;
        case 1: word = &cpu->cx; break;
        case 2: word = &cpu->dx; break;
        case 3: word = &cpu->bx; break;
        case 4: word = &cpu->ax; high_byte = 1; break;
        case 5: word = &cpu->cx; high_byte = 1; break;
        case 6: word = &cpu->dx; high_byte = 1; break;
        default: word = &cpu->bx; high_byte = 1; break;
    }
    if (high_byte) {
        *word = (uint16_t)((*word & 0x00FF) | ((uint16_t)value << 8));
    } else {
        *word = (uint16_t)((*word & 0xFF00) | value);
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

static const char *segment_name(uint8_t index) {
    switch (index & 3) {
        case 0: return "ES";
        case 1: return "CS";
        case 2: return "SS";
        default: return "DS";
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
    /* Fetch from CS:IP and advance IP so the next byte belongs to this instruction. */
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

typedef struct {
    uint8_t is_register;
    uint8_t register_index;
    uint16_t segment;
    uint16_t offset;
} X86Rm16;

static X86Rm16 decode_rm16(
    X86Cpu *cpu,
    const uint8_t *memory,
    uint8_t modrm,
    int segment_override
) {
    /* Decode the x86 ModR/M byte into either a register or a segment:offset address. */
    uint8_t mod = modrm >> 6;
    uint8_t rm = modrm & 7;
    X86Rm16 operand = {0};
    if (mod == 3) {
        operand.is_register = 1;
        operand.register_index = rm;
        return operand;
    }

    uint16_t base = 0;
    int uses_bp = 0;
    switch (rm) {
        case 0:
            base = (uint16_t)(cpu->bx + cpu->si);
            break;
        case 1:
            base = (uint16_t)(cpu->bx + cpu->di);
            break;
        case 2:
            base = (uint16_t)(cpu->bp + cpu->si);
            uses_bp = 1;
            break;
        case 3:
            base = (uint16_t)(cpu->bp + cpu->di);
            uses_bp = 1;
            break;
        case 4:
            base = cpu->si;
            break;
        case 5:
            base = cpu->di;
            break;
        case 6:
            if (mod == 0) {
                operand.offset = fetch16(cpu, memory);
            } else {
                base = cpu->bp;
                uses_bp = 1;
            }
            break;
        default:
            base = cpu->bx;
            break;
    }

    if (!(mod == 0 && rm == 6)) {
        operand.offset = base;
        if (mod == 1) {
            operand.offset = (uint16_t)(
                operand.offset + (int8_t)fetch8(cpu, memory)
            );
        } else if (mod == 2) {
            operand.offset = (uint16_t)(operand.offset + fetch16(cpu, memory));
        }
    }
    operand.segment = segment_override >= 0
        ? *segment16(cpu, (uint8_t)segment_override)
        : (uses_bp ? cpu->ss : cpu->ds);
    return operand;
}

static uint16_t read_segment16(
    const uint8_t *memory,
    uint16_t segment,
    uint16_t offset
);

static uint16_t read_rm16(
    const X86Cpu *cpu,
    const uint8_t *memory,
    X86Rm16 operand
) {
    if (operand.is_register) {
        return register16_value(cpu, operand.register_index);
    }
    return read_segment16(memory, operand.segment, operand.offset);
}

static uint16_t read_segment16(
    const uint8_t *memory,
    uint16_t segment,
    uint16_t offset
) {
    uint32_t low_address = x86_physical_address(segment, offset);
    uint32_t high_address = x86_physical_address(segment, (uint16_t)(offset + 1));
    return (uint16_t)(memory[low_address] | ((uint16_t)memory[high_address] << 8));
}

static uint8_t read_segment8(
    const uint8_t *memory,
    uint16_t segment,
    uint16_t offset
) {
    return memory[x86_physical_address(segment, offset)];
}

static void write_segment8(
    uint8_t *memory,
    uint16_t segment,
    uint16_t offset,
    uint8_t value
) {
    memory[x86_physical_address(segment, offset)] = value;
}

static void write_segment16(
    uint8_t *memory,
    uint16_t segment,
    uint16_t offset,
    uint16_t value
) {
    uint32_t low_address = x86_physical_address(segment, offset);
    uint32_t high_address = x86_physical_address(segment, (uint16_t)(offset + 1));
    memory[low_address] = (uint8_t)value;
    memory[high_address] = (uint8_t)(value >> 8);
}

static void write_rm16(
    X86Cpu *cpu,
    uint8_t *memory,
    X86Rm16 operand,
    uint16_t value
) {
    if (operand.is_register) {
        *register16(cpu, operand.register_index) = value;
        return;
    }
    write_segment16(memory, operand.segment, operand.offset, value);
}

static uint8_t read_rm8(
    const X86Cpu *cpu,
    const uint8_t *memory,
    X86Rm16 operand
) {
    if (operand.is_register) {
        return register8_value(cpu, operand.register_index);
    }
    return memory[x86_physical_address(operand.segment, operand.offset)];
}

static void write_rm8(
    X86Cpu *cpu,
    uint8_t *memory,
    X86Rm16 operand,
    uint8_t value
) {
    if (operand.is_register) {
        set_register8(cpu, operand.register_index, value);
    } else {
        memory[x86_physical_address(operand.segment, operand.offset)] = value;
    }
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

static void set_szp8(X86Cpu *cpu, uint8_t result) {
    cpu->flags &= (uint16_t)~(X86_FLAG_SIGN | X86_FLAG_ZERO | X86_FLAG_PARITY);
    if (result == 0) cpu->flags |= X86_FLAG_ZERO;
    if (result & 0x80) cpu->flags |= X86_FLAG_SIGN;

    uint8_t ones = 0;
    for (uint8_t bit = 0; bit < 8; ++bit) {
        ones += (result >> bit) & 1;
    }
    if ((ones & 1) == 0) cpu->flags |= X86_FLAG_PARITY;
}

typedef enum {
    X86_ALU_ADD,
    X86_ALU_ADC,
    X86_ALU_OR,
    X86_ALU_AND,
    X86_ALU_SUB,
    X86_ALU_SBB,
    X86_ALU_XOR,
    X86_ALU_CMP,
    X86_ALU_TEST
} X86AluOperation;

static uint16_t execute_alu16(
    X86Cpu *cpu,
    X86AluOperation operation,
    uint16_t left,
    uint16_t right
) {
    uint16_t result;
    uint32_t carry_in = (cpu->flags & X86_FLAG_CARRY) != 0;
    cpu->flags &= (uint16_t)~(
        X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
        X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW
    );

    switch (operation) {
        case X86_ALU_ADD: {
            uint32_t wide = (uint32_t)left + right;
            result = (uint16_t)wide;
            if (wide > 0xFFFFu) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x0010) cpu->flags |= X86_FLAG_AUX;
            if ((~(left ^ right) & (left ^ result)) & 0x8000) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        }
        case X86_ALU_ADC: {
            uint32_t wide = (uint32_t)left + right + carry_in;
            result = (uint16_t)wide;
            if (wide > 0xFFFFu) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x0010) cpu->flags |= X86_FLAG_AUX;
            if ((~(left ^ right) & (left ^ result)) & 0x8000) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        }
        case X86_ALU_SUB:
        case X86_ALU_CMP:
            result = (uint16_t)(left - right);
            if (left < right) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x0010) cpu->flags |= X86_FLAG_AUX;
            if (((left ^ right) & (left ^ result)) & 0x8000) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        case X86_ALU_SBB: {
            uint32_t subtrahend = (uint32_t)right + carry_in;
            result = (uint16_t)(left - subtrahend);
            if ((uint32_t)left < subtrahend) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x0010) cpu->flags |= X86_FLAG_AUX;
            if (((left ^ right) & (left ^ result)) & 0x8000) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        }
        case X86_ALU_OR:
            result = (uint16_t)(left | right);
            break;
        case X86_ALU_AND:
        case X86_ALU_TEST:
            result = (uint16_t)(left & right);
            break;
        case X86_ALU_XOR:
            result = (uint16_t)(left ^ right);
            break;
        default:
            result = 0;
            break;
    }

    set_szp(cpu, result);
    return result;
}

static uint8_t execute_alu8(
    X86Cpu *cpu,
    X86AluOperation operation,
    uint8_t left,
    uint8_t right
) {
    uint8_t result;
    uint16_t carry_in = (cpu->flags & X86_FLAG_CARRY) != 0;
    cpu->flags &= (uint16_t)~(
        X86_FLAG_CARRY | X86_FLAG_PARITY | X86_FLAG_AUX |
        X86_FLAG_ZERO | X86_FLAG_SIGN | X86_FLAG_OVERFLOW
    );

    switch (operation) {
        case X86_ALU_ADD: {
            uint16_t wide = (uint16_t)left + right;
            result = (uint8_t)wide;
            if (wide > 0xFFu) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x10) cpu->flags |= X86_FLAG_AUX;
            if ((~(left ^ right) & (left ^ result)) & 0x80) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        }
        case X86_ALU_ADC: {
            uint16_t wide = (uint16_t)left + right + carry_in;
            result = (uint8_t)wide;
            if (wide > 0xFFu) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x10) cpu->flags |= X86_FLAG_AUX;
            if ((~(left ^ right) & (left ^ result)) & 0x80) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        }
        case X86_ALU_SUB:
        case X86_ALU_CMP:
            result = (uint8_t)(left - right);
            if (left < right) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x10) cpu->flags |= X86_FLAG_AUX;
            if (((left ^ right) & (left ^ result)) & 0x80) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        case X86_ALU_SBB: {
            uint16_t subtrahend = (uint16_t)right + carry_in;
            result = (uint8_t)(left - subtrahend);
            if ((uint16_t)left < subtrahend) cpu->flags |= X86_FLAG_CARRY;
            if ((left ^ right ^ result) & 0x10) cpu->flags |= X86_FLAG_AUX;
            if (((left ^ right) & (left ^ result)) & 0x80) {
                cpu->flags |= X86_FLAG_OVERFLOW;
            }
            break;
        }
        case X86_ALU_OR:
            result = (uint8_t)(left | right);
            break;
        case X86_ALU_AND:
        case X86_ALU_TEST:
            result = (uint8_t)(left & right);
            break;
        case X86_ALU_XOR:
            result = (uint8_t)(left ^ right);
            break;
        default:
            result = 0;
            break;
    }

    set_szp8(cpu, result);
    return result;
}

static uint16_t execute_inc_dec16(
    X86Cpu *cpu,
    uint16_t value,
    int decrement
) {
    uint16_t carry = cpu->flags & X86_FLAG_CARRY;
    uint16_t result = execute_alu16(
        cpu,
        decrement ? X86_ALU_SUB : X86_ALU_ADD,
        value,
        1
    );
    cpu->flags = (uint16_t)((cpu->flags & ~X86_FLAG_CARRY) | carry);
    return result;
}

static const char *alu_operation_name(X86AluOperation operation) {
    switch (operation) {
        case X86_ALU_ADD: return "ADD";
        case X86_ALU_ADC: return "ADC";
        case X86_ALU_OR: return "OR";
        case X86_ALU_AND: return "AND";
        case X86_ALU_SUB: return "SUB";
        case X86_ALU_SBB: return "SBB";
        case X86_ALU_XOR: return "XOR";
        case X86_ALU_CMP: return "CMP";
        case X86_ALU_TEST: return "TEST";
        default: return "ALU";
    }
}

static int binary_alu_info(
    uint8_t opcode,
    X86AluOperation *operation,
    uint8_t *direction
) {
    switch (opcode) {
        case 0x01: case 0x03:
            *operation = X86_ALU_ADD;
            break;
        case 0x11: case 0x13:
            *operation = X86_ALU_ADC;
            break;
        case 0x09: case 0x0B:
            *operation = X86_ALU_OR;
            break;
        case 0x21: case 0x23:
            *operation = X86_ALU_AND;
            break;
        case 0x29: case 0x2B:
            *operation = X86_ALU_SUB;
            break;
        case 0x19: case 0x1B:
            *operation = X86_ALU_SBB;
            break;
        case 0x31: case 0x33:
            *operation = X86_ALU_XOR;
            break;
        case 0x39: case 0x3B:
            *operation = X86_ALU_CMP;
            break;
        case 0x85:
            *operation = X86_ALU_TEST;
            *direction = 0;
            return 1;
        default:
            return 0;
    }
    *direction = opcode & 0x02 ? 1 : 0;
    return 1;
}

static int binary_alu8_info(
    uint8_t opcode,
    X86AluOperation *operation,
    uint8_t *direction
) {
    switch (opcode) {
        case 0x00: case 0x02:
            *operation = X86_ALU_ADD;
            break;
        case 0x10: case 0x12:
            *operation = X86_ALU_ADC;
            break;
        case 0x08: case 0x0A:
            *operation = X86_ALU_OR;
            break;
        case 0x20: case 0x22:
            *operation = X86_ALU_AND;
            break;
        case 0x28: case 0x2A:
            *operation = X86_ALU_SUB;
            break;
        case 0x18: case 0x1A:
            *operation = X86_ALU_SBB;
            break;
        case 0x30: case 0x32:
            *operation = X86_ALU_XOR;
            break;
        case 0x38: case 0x3A:
            *operation = X86_ALU_CMP;
            break;
        case 0x84:
            *operation = X86_ALU_TEST;
            *direction = 0;
            return 1;
        default:
            return 0;
    }
    *direction = opcode & 0x02 ? 1 : 0;
    return 1;
}

static int immediate_alu_operation(
    uint8_t group,
    X86AluOperation *operation
) {
    switch (group) {
        case 0: *operation = X86_ALU_ADD; return 1;
        case 1: *operation = X86_ALU_OR; return 1;
        case 2: *operation = X86_ALU_ADC; return 1;
        case 3: *operation = X86_ALU_SBB; return 1;
        case 4: *operation = X86_ALU_AND; return 1;
        case 5: *operation = X86_ALU_SUB; return 1;
        case 6: *operation = X86_ALU_XOR; return 1;
        case 7: *operation = X86_ALU_CMP; return 1;
        default: return 0;
    }
}

static int accumulator_alu8_info(
    uint8_t opcode,
    X86AluOperation *operation,
    int *writes_result
) {
    switch (opcode) {
        case 0x04: *operation = X86_ALU_ADD; break;
        case 0x14: *operation = X86_ALU_ADC; break;
        case 0x0C: *operation = X86_ALU_OR; break;
        case 0x24: *operation = X86_ALU_AND; break;
        case 0x2C: *operation = X86_ALU_SUB; break;
        case 0x1C: *operation = X86_ALU_SBB; break;
        case 0x34: *operation = X86_ALU_XOR; break;
        case 0x3C: *operation = X86_ALU_CMP; break;
        case 0xA8: *operation = X86_ALU_TEST; break;
        default: return 0;
    }
    *writes_result = *operation != X86_ALU_CMP && *operation != X86_ALU_TEST;
    return 1;
}

static int is_byte_operand_opcode(uint8_t opcode) {
    if ((opcode >= 0xB0 && opcode <= 0xB7) ||
        opcode == 0xA4 || opcode == 0xA6 ||
        opcode == 0xAA || opcode == 0xAC || opcode == 0xAE) {
        return 1;
    }
    switch (opcode) {
        case 0x00: case 0x02: case 0x04: case 0x08: case 0x0A: case 0x0C:
        case 0x10: case 0x12: case 0x14: case 0x18: case 0x1A: case 0x1C:
        case 0x20: case 0x22: case 0x24: case 0x28: case 0x2A: case 0x2C:
        case 0x30: case 0x32: case 0x34: case 0x38: case 0x3A: case 0x3C:
        case 0x80: case 0x84: case 0x88: case 0x8A: case 0xA8: case 0xC6:
        case 0xF6:
            return 1;
        default:
            return 0;
    }
}

static void execute_binary_alu(
    X86Cpu *cpu,
    uint8_t *memory,
    uint8_t modrm,
    X86AluOperation operation,
    uint8_t direction,
    int segment_override
) {
    uint8_t register_index = (modrm >> 3) & 7;
    X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
    uint16_t rm_value = read_rm16(cpu, memory, operand);
    uint16_t register_value = register16_value(cpu, register_index);
    uint16_t result;

    if (direction) {
        result = execute_alu16(cpu, operation, register_value, rm_value);
        if (operation != X86_ALU_CMP && operation != X86_ALU_TEST) {
            *register16(cpu, register_index) = result;
        }
    } else {
        result = execute_alu16(cpu, operation, rm_value, register_value);
        if (operation != X86_ALU_CMP && operation != X86_ALU_TEST) {
            write_rm16(cpu, memory, operand, result);
        }
    }
}

static void execute_binary_alu8(
    X86Cpu *cpu,
    uint8_t *memory,
    uint8_t modrm,
    X86AluOperation operation,
    uint8_t direction,
    int segment_override
) {
    uint8_t register_index = (modrm >> 3) & 7;
    X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
    uint8_t rm_value = read_rm8(cpu, memory, operand);
    uint8_t register_value = register8_value(cpu, register_index);
    uint8_t result;

    if (direction) {
        result = execute_alu8(cpu, operation, register_value, rm_value);
        if (operation != X86_ALU_CMP && operation != X86_ALU_TEST) {
            set_register8(cpu, register_index, result);
        }
    } else {
        result = execute_alu8(cpu, operation, rm_value, register_value);
        if (operation != X86_ALU_CMP && operation != X86_ALU_TEST) {
            write_rm8(cpu, memory, operand, result);
        }
    }
}

static void add_ax_imm16(X86Cpu *cpu, uint16_t immediate) {
    cpu->ax = execute_alu16(cpu, X86_ALU_ADD, cpu->ax, immediate);
}

static void sub_ax_imm16(X86Cpu *cpu, uint16_t immediate) {
    cpu->ax = execute_alu16(cpu, X86_ALU_SUB, cpu->ax, immediate);
}

static void set_ah(X86Cpu *cpu, uint8_t value) {
    cpu->ax = (uint16_t)((cpu->ax & 0x00FF) | ((uint16_t)value << 8));
}

static void set_al(X86Cpu *cpu, uint8_t value) {
    cpu->ax = (uint16_t)((cpu->ax & 0xFF00) | value);
}

static void set_interrupt_return_carry(
    X86Cpu *cpu,
    uint8_t *memory,
    int carry
) {
    uint16_t flags_offset = (uint16_t)(cpu->sp + 4);
    uint32_t flags_address = x86_physical_address(cpu->ss, flags_offset);
    uint16_t return_flags = read_u16_le(memory + flags_address);

    if (carry) {
        cpu->flags |= X86_FLAG_CARRY;
        return_flags |= X86_FLAG_CARRY;
    } else {
        cpu->flags &= (uint16_t)~X86_FLAG_CARRY;
        return_flags &= (uint16_t)~X86_FLAG_CARRY;
    }

    write_u16_le(memory + flags_address, return_flags);
}

static void bios_disk_service(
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
        set_ah(cpu, error);
        set_al(cpu, 0);
        set_interrupt_return_carry(cpu, memory, 1);
        snprintf(trace_out, trace_cap, "BIOS INT 13h read failed (AH=0x%02X)", error);
        return;
    }

    set_ah(cpu, 0);
    set_al(cpu, count);
    set_interrupt_return_carry(cpu, memory, 0);
    snprintf(trace_out, trace_cap, "BIOS INT 13h read %u sector(s) from CHS %u/%u/%u",
             count, cylinder, head, sector);
}

#define X86_BIOS_CURSOR_OFFSET 0x450
#define X86_TEXT_VIDEO_ADDRESS 0xB8000
#define X86_TEXT_COLUMNS 80
#define X86_TEXT_ROWS 25
#define X86_TEXT_ATTRIBUTE 0x07

static void bios_video_scroll(uint8_t *memory) {
    const uint32_t row_bytes = X86_TEXT_COLUMNS * 2;
    memmove(
        memory + X86_TEXT_VIDEO_ADDRESS,
        memory + X86_TEXT_VIDEO_ADDRESS + row_bytes,
        (X86_TEXT_ROWS - 1) * row_bytes
    );
    for (uint32_t column = 0; column < X86_TEXT_COLUMNS; ++column) {
        uint32_t address = X86_TEXT_VIDEO_ADDRESS +
                           (X86_TEXT_ROWS - 1) * row_bytes + column * 2;
        memory[address] = ' ';
        memory[address + 1] = X86_TEXT_ATTRIBUTE;
    }
}

static void bios_video_advance(
    uint8_t *memory,
    uint8_t *row,
    uint8_t *column
) {
    *column = (uint8_t)(*column + 1);
    if (*column >= X86_TEXT_COLUMNS) {
        *column = 0;
        *row = (uint8_t)(*row + 1);
    }
    if (*row >= X86_TEXT_ROWS) {
        bios_video_scroll(memory);
        *row = X86_TEXT_ROWS - 1;
    }
}

static void bios_video_service(
    X86Cpu *cpu,
    uint8_t *memory,
    char *trace_out,
    uint32_t trace_cap
) {
    uint8_t function = (uint8_t)(cpu->ax >> 8);
    if (function != 0x0E || (cpu->bx >> 8) != 0) {
        cpu->status = X86_STATUS_FAULT;
        snprintf(trace_out, trace_cap,
                 "FAULT: unsupported BIOS INT 10h function/page");
        return;
    }

    uint8_t column = memory[X86_BIOS_CURSOR_OFFSET];
    uint8_t row = memory[X86_BIOS_CURSOR_OFFSET + 1];
    if (column >= X86_TEXT_COLUMNS || row >= X86_TEXT_ROWS) {
        cpu->status = X86_STATUS_FAULT;
        snprintf(trace_out, trace_cap,
                 "FAULT: invalid BIOS text cursor position");
        return;
    }

    uint8_t character = (uint8_t)cpu->ax;
    if (character == '\r') {
        column = 0;
    } else if (character == '\n') {
        row = (uint8_t)(row + 1);
        if (row >= X86_TEXT_ROWS) {
            bios_video_scroll(memory);
            row = X86_TEXT_ROWS - 1;
        }
    } else if (character == '\b') {
        if (column > 0) {
            column--;
        }
    } else if (character == '\t') {
        uint8_t spaces = (uint8_t)(8 - (column & 7));
        while (spaces-- > 0) {
            uint32_t address = X86_TEXT_VIDEO_ADDRESS +
                ((uint32_t)row * X86_TEXT_COLUMNS + column) * 2;
            memory[address] = ' ';
            memory[address + 1] = X86_TEXT_ATTRIBUTE;
            bios_video_advance(memory, &row, &column);
        }
    } else {
        uint32_t address = X86_TEXT_VIDEO_ADDRESS +
            ((uint32_t)row * X86_TEXT_COLUMNS + column) * 2;
        memory[address] = character;
        memory[address + 1] = X86_TEXT_ATTRIBUTE;
        bios_video_advance(memory, &row, &column);
    }

    memory[X86_BIOS_CURSOR_OFFSET] = column;
    memory[X86_BIOS_CURSOR_OFFSET + 1] = row;
    snprintf(trace_out, trace_cap,
             "BIOS INT 10h teletype AL=0x%02X", character);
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

static int is_string_opcode(uint8_t opcode) {
    return opcode >= 0xA4 && opcode <= 0xAF;
}

static void execute_string_instruction(
    X86Cpu *cpu,
    uint8_t *memory,
    uint8_t opcode,
    int segment_override,
    uint8_t repeat_prefix,
    uint16_t instruction_ip,
    char *trace_out,
    uint32_t trace_cap
) {
    int byte_operation = (opcode & 1) == 0;
    uint16_t size = byte_operation ? 1 : 2;
    int repeating = repeat_prefix != 0;

    if (repeating && cpu->cx == 0) {
        snprintf(trace_out, trace_cap, "%s string count is zero",
                 repeat_prefix == 0xF2 ? "REPNE" : "REP");
        return;
    }

    uint16_t source_segment = segment_override >= 0
        ? *segment16(cpu, (uint8_t)segment_override)
        : cpu->ds;
    int16_t delta = (cpu->flags & X86_FLAG_DIRECTION) ? -(int16_t)size : (int16_t)size;
    uint8_t source_byte;
    uint8_t destination_byte;
    uint16_t source_word;
    uint16_t destination_word;
    const char *name;

    switch (opcode) {
        case 0xA4:
            source_byte = read_segment8(memory, source_segment, cpu->si);
            write_segment8(memory, cpu->es, cpu->di, source_byte);
            cpu->si = (uint16_t)(cpu->si + delta);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "MOVSB";
            break;
        case 0xA5:
            source_word = read_segment16(memory, source_segment, cpu->si);
            write_segment16(memory, cpu->es, cpu->di, source_word);
            cpu->si = (uint16_t)(cpu->si + delta);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "MOVSW";
            break;
        case 0xA6:
            source_byte = read_segment8(memory, source_segment, cpu->si);
            destination_byte = read_segment8(memory, cpu->es, cpu->di);
            (void)execute_alu8(cpu, X86_ALU_CMP, source_byte, destination_byte);
            cpu->si = (uint16_t)(cpu->si + delta);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "CMPSB";
            break;
        case 0xA7:
            source_word = read_segment16(memory, source_segment, cpu->si);
            destination_word = read_segment16(memory, cpu->es, cpu->di);
            (void)execute_alu16(cpu, X86_ALU_CMP, source_word, destination_word);
            cpu->si = (uint16_t)(cpu->si + delta);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "CMPSW";
            break;
        case 0xAA:
            write_segment8(memory, cpu->es, cpu->di, (uint8_t)cpu->ax);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "STOSB";
            break;
        case 0xAB:
            write_segment16(memory, cpu->es, cpu->di, cpu->ax);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "STOSW";
            break;
        case 0xAC:
            set_al(cpu, read_segment8(memory, source_segment, cpu->si));
            cpu->si = (uint16_t)(cpu->si + delta);
            name = "LODSB";
            break;
        case 0xAD:
            cpu->ax = read_segment16(memory, source_segment, cpu->si);
            cpu->si = (uint16_t)(cpu->si + delta);
            name = "LODSW";
            break;
        case 0xAE:
            destination_byte = read_segment8(memory, cpu->es, cpu->di);
            (void)execute_alu8(
                cpu, X86_ALU_CMP, (uint8_t)cpu->ax, destination_byte
            );
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "SCASB";
            break;
        default:
            destination_word = read_segment16(memory, cpu->es, cpu->di);
            (void)execute_alu16(cpu, X86_ALU_CMP, cpu->ax, destination_word);
            cpu->di = (uint16_t)(cpu->di + delta);
            name = "SCASW";
            break;
    }

    if (repeating) {
        cpu->cx = (uint16_t)(cpu->cx - 1);
        int continue_repeat = cpu->cx != 0;
        if (continue_repeat &&
            (opcode == 0xA6 || opcode == 0xA7 ||
             opcode == 0xAE || opcode == 0xAF)) {
            int zero = (cpu->flags & X86_FLAG_ZERO) != 0;
            continue_repeat = repeat_prefix == 0xF3 ? zero : !zero;
        }
        if (continue_repeat) {
            /* REP executes one element per step; keep IP on the prefix for tracing/resume. */
            cpu->ip = instruction_ip;
        }
    }

    if (repeating) {
        snprintf(trace_out, trace_cap, "%s %s",
                 repeat_prefix == 0xF2 ? "REPNE" : "REP", name);
    } else {
        snprintf(trace_out, trace_cap, "%s", name);
    }
}

uint8_t x86_step(
    X86Cpu *cpu,
    uint8_t *memory,
    const uint8_t *disk,
    size_t disk_size,
    char *trace_out,
    uint32_t trace_cap
) {
    /* Execute one instruction, update its trace text, and return its chip-change flags. */
    if (cpu->status != X86_STATUS_RUNNING) {
        snprintf(trace_out, trace_cap, "IDLE (status=0x%02X)", cpu->status);
        return 0;
    }

    uint16_t instruction_ip = cpu->ip;
    uint8_t opcode = fetch8(cpu, memory);
    cpu->cycles++;
    uint8_t operand32 = 0;
    uint8_t repeat_prefix = 0;
    uint8_t prefix_count = 0;
    int segment_override = -1;
    for (;;) {
        int is_prefix = 1;
        switch (opcode) {
            case 0x26: segment_override = 0; break;
            case 0x2E: segment_override = 1; break;
            case 0x36: segment_override = 2; break;
            case 0x3E: segment_override = 3; break;
            case 0x66: operand32 = 1; break;
            case 0xF2: case 0xF3: repeat_prefix = opcode; break;
            default: is_prefix = 0; break;
        }
        if (!is_prefix) {
            break;
        }
        prefix_count++;
        if (prefix_count >= 15) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: instruction exceeds 15 bytes");
            return 1;
        }
        opcode = fetch8(cpu, memory);
    }

    if (operand32 && opcode != 0xEA && !is_byte_operand_opcode(opcode)) {
        cpu->status = X86_STATUS_FAULT;
        snprintf(trace_out, trace_cap, "FAULT: unsupported operand-size prefix at %04X:%04X",
                 cpu->cs, instruction_ip);
    } else if (is_string_opcode(opcode)) {
        execute_string_instruction(
            cpu, memory, opcode, segment_override, repeat_prefix,
            instruction_ip, trace_out, trace_cap
        );
    } else if (opcode == 0x90) {
        snprintf(trace_out, trace_cap, "NOP");
    } else if (opcode >= 0x91 && opcode <= 0x97) {
        uint8_t register_index = opcode - 0x90;
        uint16_t *value = register16(cpu, register_index);
        uint16_t accumulator = cpu->ax;
        cpu->ax = *value;
        *value = accumulator;
        snprintf(trace_out, trace_cap, "XCHG AX, r%u", register_index);
    } else if (opcode == 0xFA) {
        cpu->flags &= (uint16_t)~X86_FLAG_INTERRUPT;
        snprintf(trace_out, trace_cap, "CLI");
    } else if (opcode == 0xFB) {
        cpu->flags |= X86_FLAG_INTERRUPT;
        snprintf(trace_out, trace_cap, "STI");
    } else if (opcode == 0xFC) {
        cpu->flags &= (uint16_t)~X86_FLAG_DIRECTION;
        snprintf(trace_out, trace_cap, "CLD");
    } else if (opcode == 0xFD) {
        cpu->flags |= X86_FLAG_DIRECTION;
        snprintf(trace_out, trace_cap, "STD");
    } else if (opcode == 0x98) {
        cpu->ax = (uint16_t)(int16_t)(int8_t)(uint8_t)cpu->ax;
        snprintf(trace_out, trace_cap, "CBW");
    } else if (opcode == 0x99) {
        cpu->dx = (cpu->ax & 0x8000) != 0 ? 0xFFFF : 0;
        snprintf(trace_out, trace_cap, "CWD");
    } else if (opcode == 0xD0) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t operation = (modrm >> 3) & 7;
        if (operation != 1) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap,
                     "FAULT: unsupported D0 group operation %u", operation);
            return 1;
        }

        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        uint8_t value = read_rm8(cpu, memory, operand);
        uint8_t result = (uint8_t)((value >> 1) | (value << 7));
        cpu->flags &= (uint16_t)~(X86_FLAG_CARRY | X86_FLAG_OVERFLOW);
        if ((value & 1) != 0) {
            cpu->flags |= X86_FLAG_CARRY;
        }
        if (((result >> 7) ^ (result >> 6)) != 0) {
            cpu->flags |= X86_FLAG_OVERFLOW;
        }
        write_rm8(cpu, memory, operand, result);
        snprintf(trace_out, trace_cap, "ROR r/m8, 1");
    } else if (opcode == 0xD1 || opcode == 0xD3) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t operation = (modrm >> 3) & 7;
        if (operation != 5) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap,
                     "FAULT: unsupported D%X group operation %u",
                     opcode & 0x0F, operation);
            return 1;
        }

        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        uint8_t count = opcode == 0xD1 ? 1 : (uint8_t)(cpu->cx & 0x1F);
        if (count != 0) {
            uint16_t value = read_rm16(cpu, memory, operand);
            uint16_t result = count >= 16
                ? 0
                : (uint16_t)(value >> count);
            if (count <= 16) {
                cpu->flags &= (uint16_t)~X86_FLAG_CARRY;
                if ((value & (1u << (count - 1))) != 0) {
                    cpu->flags |= X86_FLAG_CARRY;
                }
            }
            set_szp(cpu, result);
            if (count == 1) {
                cpu->flags &= (uint16_t)~X86_FLAG_OVERFLOW;
                if ((value & 0x8000) != 0) {
                    cpu->flags |= X86_FLAG_OVERFLOW;
                }
            }
            write_rm16(cpu, memory, operand, result);
        }
        snprintf(trace_out, trace_cap, opcode == 0xD1 ? "SHR r/m16, 1" : "SHR r/m16, CL");
    } else if (opcode == 0xF6 || opcode == 0xF7) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t operation = (modrm >> 3) & 7;
        int is_byte_divide = opcode == 0xF6 && operation == 6;
        int is_word_divide = opcode == 0xF7 && operation == 6;
        if (operation != 4 && !is_byte_divide && !is_word_divide) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap,
                     "FAULT: unsupported %s group operation %u",
                     opcode == 0xF6 ? "F6" : "F7", operation);
            return 1;
        }

        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (is_word_divide) {
            uint16_t divisor = read_rm16(cpu, memory, operand);
            uint32_t dividend = ((uint32_t)cpu->dx << 16) | cpu->ax;
            if (divisor == 0 || dividend / divisor > 0xFFFF) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap,
                         "FAULT: divide error in DIV r/m16");
                return 1;
            }
            cpu->ax = (uint16_t)(dividend / divisor);
            cpu->dx = (uint16_t)(dividend % divisor);
            snprintf(trace_out, trace_cap, "DIV r/m16");
        } else if (is_byte_divide) {
            uint8_t divisor = read_rm8(cpu, memory, operand);
            uint16_t dividend = cpu->ax;
            if (divisor == 0 || dividend / divisor > 0xFF) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap,
                         "FAULT: divide error in DIV r/m8");
                return 1;
            }
            set_al(cpu, (uint8_t)(dividend / divisor));
            set_ah(cpu, (uint8_t)(dividend % divisor));
            snprintf(trace_out, trace_cap, "DIV r/m8");
        } else if (opcode == 0xF6) {
            uint16_t product = (uint16_t)(uint8_t)cpu->ax *
                               read_rm8(cpu, memory, operand);
            cpu->ax = product;
            cpu->flags &= (uint16_t)~(X86_FLAG_CARRY | X86_FLAG_OVERFLOW);
            if ((product & 0xFF00) != 0) {
                cpu->flags |= X86_FLAG_CARRY | X86_FLAG_OVERFLOW;
            }
            snprintf(trace_out, trace_cap, "MUL r/m8");
        } else {
            uint32_t product = (uint32_t)cpu->ax *
                               read_rm16(cpu, memory, operand);
            cpu->ax = (uint16_t)product;
            cpu->dx = (uint16_t)(product >> 16);
            cpu->flags &= (uint16_t)~(X86_FLAG_CARRY | X86_FLAG_OVERFLOW);
            if (cpu->dx != 0) {
                cpu->flags |= X86_FLAG_CARRY | X86_FLAG_OVERFLOW;
            }
            snprintf(trace_out, trace_cap, "MUL r/m16");
        }
    } else if (opcode == 0xF4) {
        cpu->status = X86_STATUS_HALTED;
        snprintf(trace_out, trace_cap, "HLT");
    } else if (opcode == 0x9C) {
        push16(cpu, memory, (uint16_t)(cpu->flags | 0x0002));
        snprintf(trace_out, trace_cap, "PUSHF");
    } else if (opcode == 0x9D) {
        cpu->flags = (uint16_t)(pop16(cpu, memory) | 0x0002);
        snprintf(trace_out, trace_cap, "POPF");
    } else if (opcode == 0xCF) {
        cpu->ip = pop16(cpu, memory);
        cpu->cs = pop16(cpu, memory);
        cpu->flags = (uint16_t)(pop16(cpu, memory) | 0x0002);
        snprintf(trace_out, trace_cap, "IRET");
    } else if (opcode == 0x06 || opcode == 0x0E ||
               opcode == 0x16 || opcode == 0x1E) {
        uint8_t index = (opcode >> 3) & 3;
        push16(cpu, memory, *segment16(cpu, index));
        snprintf(trace_out, trace_cap, "PUSH %s", segment_name(index));
    } else if (opcode == 0x07 || opcode == 0x17 || opcode == 0x1F) {
        uint8_t index = (opcode >> 3) & 3;
        *segment16(cpu, index) = pop16(cpu, memory);
        snprintf(trace_out, trace_cap, "POP %s", segment_name(index));
    } else if (opcode >= 0x50 && opcode <= 0x57) {
        uint8_t index = opcode - 0x50;
        push16(cpu, memory, *register16(cpu, index));
        snprintf(trace_out, trace_cap, "PUSH r%u", index);
    } else if (opcode >= 0x58 && opcode <= 0x5F) {
        uint8_t index = opcode - 0x58;
        *register16(cpu, index) = pop16(cpu, memory);
        snprintf(trace_out, trace_cap, "POP r%u", index);
    } else if (opcode >= 0x40 && opcode <= 0x4F) {
        uint8_t index = opcode & 7;
        int decrement = opcode >= 0x48;
        uint16_t *value = register16(cpu, index);
        *value = execute_inc_dec16(cpu, *value, decrement);
        snprintf(trace_out, trace_cap, "%s r%u",
                 decrement ? "DEC" : "INC", index);
    } else if (opcode == 0x68) {
        push16(cpu, memory, fetch16(cpu, memory));
        snprintf(trace_out, trace_cap, "PUSH imm16");
    } else if (opcode == 0x6A) {
        int8_t immediate = (int8_t)fetch8(cpu, memory);
        push16(cpu, memory, (uint16_t)(int16_t)immediate);
        snprintf(trace_out, trace_cap, "PUSH sign-extended imm8");
    } else if (opcode >= 0xB0 && opcode <= 0xB7) {
        uint8_t immediate = fetch8(cpu, memory);
        uint8_t index = opcode - 0xB0;
        set_register8(cpu, index, immediate);
        snprintf(trace_out, trace_cap, "MOV r8, 0x%02X", immediate);
    } else if (opcode == 0xC4) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t register_index = (modrm >> 3) & 7;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (operand.is_register) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap,
                     "FAULT: LES requires a memory operand");
            return 1;
        }

        uint16_t offset = read_segment16(
            memory, operand.segment, operand.offset
        );
        uint16_t segment = read_segment16(
            memory, operand.segment, (uint16_t)(operand.offset + 2)
        );
        *register16(cpu, register_index) = offset;
        cpu->es = segment;
        snprintf(trace_out, trace_cap, "LES r%u, m16:16", register_index);
    } else if (opcode == 0x86 || opcode == 0x88 ||
               opcode == 0x8A || opcode == 0xC6) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t register_index = (modrm >> 3) & 7;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (opcode == 0x86) {
            uint8_t rm_value = read_rm8(cpu, memory, operand);
            uint8_t register_value = register8_value(cpu, register_index);
            write_rm8(cpu, memory, operand, register_value);
            set_register8(cpu, register_index, rm_value);
            snprintf(trace_out, trace_cap, "XCHG r/m8, r8");
        } else if (opcode == 0x88) {
            write_rm8(cpu, memory, operand, register8_value(cpu, register_index));
            snprintf(trace_out, trace_cap, "MOV r/m8, r8");
        } else if (opcode == 0x8A) {
            set_register8(cpu, register_index, read_rm8(cpu, memory, operand));
            snprintf(trace_out, trace_cap, "MOV r8, r/m8");
        } else if (register_index == 0) {
            write_rm8(cpu, memory, operand, fetch8(cpu, memory));
            snprintf(trace_out, trace_cap, "MOV r/m8, imm8");
        } else {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported C6 group operation");
            return 1;
        }
    } else if (
        opcode == 0x00 || opcode == 0x02 ||
        opcode == 0x10 || opcode == 0x12 ||
        opcode == 0x08 || opcode == 0x0A ||
        opcode == 0x18 || opcode == 0x1A ||
        opcode == 0x20 || opcode == 0x22 ||
        opcode == 0x28 || opcode == 0x2A ||
        opcode == 0x30 || opcode == 0x32 ||
        opcode == 0x38 || opcode == 0x3A ||
        opcode == 0x84
    ) {
        uint8_t modrm = fetch8(cpu, memory);
        X86AluOperation operation;
        uint8_t direction;
        if (!binary_alu8_info(opcode, &operation, &direction)) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported 8-bit ALU opcode");
            return 1;
        }
        execute_binary_alu8(
            cpu, memory, modrm, operation, direction, segment_override
        );
        snprintf(trace_out, trace_cap, "%s %s",
                 alu_operation_name(operation),
                 direction ? "r8, r/m8" : "r/m8, r8");
    } else if (opcode == 0x80) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t group = (modrm >> 3) & 7;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        X86AluOperation operation;
        if (!immediate_alu_operation(group, &operation)) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported 8-bit immediate ALU group operation");
            return 1;
        }
        uint8_t immediate = fetch8(cpu, memory);
        uint8_t result = execute_alu8(
            cpu, operation, read_rm8(cpu, memory, operand), immediate
        );
        if (operation != X86_ALU_CMP) {
            write_rm8(cpu, memory, operand, result);
        }
        snprintf(trace_out, trace_cap, "%s r/m8, imm8",
                 alu_operation_name(operation));
    } else if (
        opcode == 0x04 || opcode == 0x0C || opcode == 0x14 ||
        opcode == 0x1C || opcode == 0x24 || opcode == 0x2C ||
        opcode == 0x34 || opcode == 0x3C ||
        opcode == 0xA8
    ) {
        X86AluOperation operation;
        int writes_result;
        if (!accumulator_alu8_info(opcode, &operation, &writes_result)) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported accumulator ALU opcode");
            return 1;
        }
        uint8_t immediate = fetch8(cpu, memory);
        uint8_t result = execute_alu8(
            cpu, operation, (uint8_t)cpu->ax, immediate
        );
        if (writes_result) {
            set_al(cpu, result);
        }
        snprintf(trace_out, trace_cap, "%s AL, 0x%02X",
                 alu_operation_name(operation), immediate);
    } else if (opcode >= 0xB8 && opcode <= 0xBF) {
        uint16_t immediate = fetch16(cpu, memory);
        uint8_t index = opcode - 0xB8;
        *register16(cpu, index) = immediate;
        snprintf(trace_out, trace_cap, "MOV r%u, 0x%04X", index, immediate);
    } else if (opcode == 0x89 || opcode == 0x8B || opcode == 0xC7) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t register_index = (modrm >> 3) & 7;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (opcode == 0x89) {
            write_rm16(cpu, memory, operand, *register16(cpu, register_index));
            snprintf(trace_out, trace_cap, "MOV r/m16, r16");
        } else if (opcode == 0x8B) {
            *register16(cpu, register_index) = read_rm16(cpu, memory, operand);
            snprintf(trace_out, trace_cap, "MOV r16, r/m16");
        } else if (register_index == 0) {
            write_rm16(cpu, memory, operand, fetch16(cpu, memory));
            snprintf(trace_out, trace_cap, "MOV r/m16, imm16");
        } else {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported C7 group operation");
            return 1;
        }
    } else if (opcode == 0x8D) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t register_index = (modrm >> 3) & 7;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (operand.is_register) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: LEA requires a memory operand");
            return 1;
        }
        *register16(cpu, register_index) = operand.offset;
        snprintf(trace_out, trace_cap, "LEA r%u, [effective address]", register_index);
    } else if (
        opcode == 0x01 || opcode == 0x03 ||
        opcode == 0x11 || opcode == 0x13 ||
        opcode == 0x09 || opcode == 0x0B ||
        opcode == 0x21 || opcode == 0x23 ||
        opcode == 0x19 || opcode == 0x1B ||
        opcode == 0x29 || opcode == 0x2B ||
        opcode == 0x31 || opcode == 0x33 ||
        opcode == 0x39 || opcode == 0x3B ||
        opcode == 0x85
    ) {
        uint8_t modrm = fetch8(cpu, memory);
        X86AluOperation operation;
        uint8_t direction;
        if (!binary_alu_info(opcode, &operation, &direction)) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported binary ALU opcode");
            return 1;
        }
        execute_binary_alu(
            cpu, memory, modrm, operation, direction, segment_override
        );
        snprintf(trace_out, trace_cap, "%s %s",
                 alu_operation_name(operation),
                 direction ? "r16, r/m16" : "r/m16, r16");
    } else if (opcode == 0x81 || opcode == 0x83) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t group = (modrm >> 3) & 7;
        X86AluOperation operation;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (!immediate_alu_operation(group, &operation)) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported immediate ALU group operation");
            return 1;
        }

        uint16_t immediate;
        if (opcode == 0x81) {
            immediate = fetch16(cpu, memory);
        } else {
            immediate = (uint16_t)(int16_t)(int8_t)fetch8(cpu, memory);
        }
        uint16_t result = execute_alu16(
            cpu, operation, read_rm16(cpu, memory, operand), immediate
        );
        if (operation != X86_ALU_CMP) {
            write_rm16(cpu, memory, operand, result);
        }
        snprintf(trace_out, trace_cap, "%s r/m16, %s",
                 alu_operation_name(operation),
                 opcode == 0x81 ? "imm16" : "sign-extended imm8");
    } else if (opcode == 0x8C || opcode == 0x8E) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t segment = (modrm >> 3) & 7;
        if (segment >= 4 || (opcode == 0x8E && segment == 1)) {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported MOV segment-register operand");
            return 1;
        }
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (opcode == 0x8C) {
            write_rm16(cpu, memory, operand, *segment16(cpu, segment));
            snprintf(trace_out, trace_cap, "MOV r/m16, Sreg%u", segment);
        } else {
            *segment16(cpu, segment) = read_rm16(cpu, memory, operand);
            snprintf(trace_out, trace_cap, "MOV Sreg%u, r/m16", segment);
        }
    } else if (opcode == 0x05) {
        uint16_t immediate = fetch16(cpu, memory);
        add_ax_imm16(cpu, immediate);
        snprintf(trace_out, trace_cap, "ADD AX, 0x%04X", immediate);
    } else if (opcode == 0x2D) {
        uint16_t immediate = fetch16(cpu, memory);
        sub_ax_imm16(cpu, immediate);
        snprintf(trace_out, trace_cap, "SUB AX, 0x%04X", immediate);
    } else if (opcode == 0x3D) {
        uint16_t immediate = fetch16(cpu, memory);
        (void)execute_alu16(cpu, X86_ALU_CMP, cpu->ax, immediate);
        snprintf(trace_out, trace_cap, "CMP AX, 0x%04X", immediate);
    } else if (opcode == 0xEB) {
        int8_t displacement = (int8_t)fetch8(cpu, memory);
        cpu->ip = (uint16_t)(cpu->ip + displacement);
        snprintf(trace_out, trace_cap, "JMP short %+d", displacement);
    } else if (opcode == 0xE9) {
        int16_t displacement = (int16_t)fetch16(cpu, memory);
        cpu->ip = (uint16_t)(cpu->ip + displacement);
        snprintf(trace_out, trace_cap, "JMP near %+d", displacement);
    } else if (opcode == 0xE8) {
        int16_t displacement = (int16_t)fetch16(cpu, memory);
        push16(cpu, memory, cpu->ip);
        cpu->ip = (uint16_t)(cpu->ip + displacement);
        snprintf(trace_out, trace_cap, "CALL near %+d", displacement);
    } else if (opcode == 0xC3 || opcode == 0xC2) {
        uint16_t stack_adjustment = opcode == 0xC2 ? fetch16(cpu, memory) : 0;
        cpu->ip = pop16(cpu, memory);
        cpu->sp = (uint16_t)(cpu->sp + stack_adjustment);
        snprintf(trace_out, trace_cap, "RET");
    } else if (opcode == 0xFF || opcode == 0x8F) {
        uint8_t modrm = fetch8(cpu, memory);
        uint8_t operation = (modrm >> 3) & 7;
        X86Rm16 operand = decode_rm16(cpu, memory, modrm, segment_override);
        if (opcode == 0xFF && operation == 5) {
            if (operand.is_register) {
                cpu->status = X86_STATUS_FAULT;
                snprintf(trace_out, trace_cap,
                         "FAULT: far JMP requires a memory operand");
                return 1;
            }
            uint16_t target_ip = read_segment16(
                memory, operand.segment, operand.offset
            );
            uint16_t target_cs = read_segment16(
                memory, operand.segment, (uint16_t)(operand.offset + 2)
            );
            cpu->ip = target_ip;
            cpu->cs = target_cs;
            snprintf(trace_out, trace_cap, "JMP far m16:16");
        } else if (opcode == 0xFF && operation == 4) {
            cpu->ip = read_rm16(cpu, memory, operand);
            snprintf(trace_out, trace_cap, "JMP r/m16");
        } else if (opcode == 0xFF && operation == 2) {
            uint16_t target = read_rm16(cpu, memory, operand);
            push16(cpu, memory, cpu->ip);
            cpu->ip = target;
            snprintf(trace_out, trace_cap, "CALL r/m16");
        } else if (opcode == 0xFF && operation == 6) {
            push16(cpu, memory, read_rm16(cpu, memory, operand));
            snprintf(trace_out, trace_cap, "PUSH r/m16");
        } else if (opcode == 0x8F && operation == 0) {
            write_rm16(cpu, memory, operand, pop16(cpu, memory));
            snprintf(trace_out, trace_cap, "POP r/m16");
        } else {
            cpu->status = X86_STATUS_FAULT;
            snprintf(trace_out, trace_cap, "FAULT: unsupported stack/control group operation");
            return 1;
        }
    } else if (opcode >= 0x70 && opcode <= 0x7F) {
        int8_t displacement = (int8_t)fetch8(cpu, memory);
        if (condition_true(cpu, opcode & 0x0F)) {
            cpu->ip = (uint16_t)(cpu->ip + displacement);
        }
        snprintf(trace_out, trace_cap, "Jcc %X %+d", opcode & 0x0F, displacement);
    } else if (opcode >= 0xE0 && opcode <= 0xE3) {
        int8_t displacement = (int8_t)fetch8(cpu, memory);
        int take_branch;
        if (opcode != 0xE3) {
            cpu->cx = (uint16_t)(cpu->cx - 1);
        }
        switch (opcode) {
            case 0xE0:
                take_branch = cpu->cx != 0 &&
                              (cpu->flags & X86_FLAG_ZERO) == 0;
                break;
            case 0xE1:
                take_branch = cpu->cx != 0 &&
                              (cpu->flags & X86_FLAG_ZERO) != 0;
                break;
            case 0xE2:
                take_branch = cpu->cx != 0;
                break;
            default:
                take_branch = cpu->cx == 0;
                break;
        }
        if (take_branch) {
            cpu->ip = (uint16_t)(cpu->ip + displacement);
        }
        snprintf(trace_out, trace_cap, "%s %+d",
                 opcode == 0xE0 ? "LOOPNE" :
                 opcode == 0xE1 ? "LOOPE" :
                 opcode == 0xE2 ? "LOOP" : "JCXZ",
                 displacement);
    } else if (opcode == 0xCD) {
        uint8_t vector = fetch8(cpu, memory);
        if (vector == X86_BIOS_DISK_VECTOR) {
            bios_disk_service(cpu, memory, disk, disk_size, trace_out, trace_cap);
        } else if (vector == X86_BIOS_VIDEO_VECTOR) {
            bios_video_service(cpu, memory, trace_out, trace_cap);
        } else {
            uint32_t vector_address = (uint32_t)vector * 4;
            uint16_t target_ip = read_u16_le(memory + vector_address);
            uint16_t target_cs = read_u16_le(memory + vector_address + 2);

            push16(cpu, memory, (uint16_t)(cpu->flags | 0x0002));
            push16(cpu, memory, cpu->cs);
            push16(cpu, memory, cpu->ip);
            cpu->flags &= (uint16_t)~(X86_FLAG_INTERRUPT | X86_FLAG_TRAP);
            cpu->cs = target_cs;
            cpu->ip = target_ip;
            snprintf(trace_out, trace_cap, "INT 0x%02X -> %04X:%04X",
                     vector, target_cs, target_ip);
        }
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
