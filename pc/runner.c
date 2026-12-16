#include "x86_cpu.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_exact_file(const char *path, uint8_t *buffer, size_t size) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "Cannot open %s: %s\n", path, strerror(errno));
        return 0;
    }

    size_t read_size = fread(buffer, 1, size, file);
    int extra = fgetc(file);
    int ok = read_size == size && extra == EOF && !ferror(file);
    if (!ok) {
        fprintf(stderr, "%s must contain exactly %zu bytes\n", path, size);
    }
    if (fclose(file) != 0) {
        fprintf(stderr, "Cannot close %s\n", path);
        return 0;
    }
    return ok;
}

static int write_exact_file(const char *path, const uint8_t *buffer, size_t size) {
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        fprintf(stderr, "Cannot write %s: %s\n", path, strerror(errno));
        return 0;
    }

    int ok = fwrite(buffer, 1, size, file) == size;
    if (fclose(file) != 0) {
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "Failed writing %s\n", path);
    }
    return ok;
}

static int parse_step_limit(const char *value, uint32_t *steps) {
    char *end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(value, &end, 10);
    if (errno != 0 || end == value || *end != '\0' ||
        parsed == 0 || parsed > UINT32_MAX) {
        return 0;
    }
    *steps = (uint32_t)parsed;
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 4 && argc != 5) {
        fprintf(stderr, "Usage: %s <cpu-state> <ram-image> <steps> [--trace]\n", argv[0]);
        return 2;
    }

    uint32_t steps;
    if (!parse_step_limit(argv[3], &steps)) {
        fprintf(stderr, "steps must be an integer from 1 to %u\n", UINT32_MAX);
        return 2;
    }
    int trace_enabled = argc == 5 && strcmp(argv[4], "--trace") == 0;
    if (argc == 5 && !trace_enabled) {
        fprintf(stderr, "Unknown option: %s\n", argv[4]);
        return 2;
    }

    uint8_t state[X86_CPU_STATE_SIZE];
    uint8_t memory[X86_MEMORY_SIZE];
    X86Cpu cpu;
    if (!read_exact_file(argv[1], state, sizeof(state)) ||
        !read_exact_file(argv[2], memory, sizeof(memory))) {
        return 1;
    }
    if (!x86_cpu_decode(&cpu, state)) {
        fprintf(stderr, "Invalid CPU status byte in %s\n", argv[1]);
        return 1;
    }

    uint32_t executed = 0;
    while (executed < steps && cpu.status == X86_STATUS_RUNNING) {
        uint16_t old_cs = cpu.cs;
        uint16_t old_ip = cpu.ip;
        char trace[128];
        if (!x86_step(&cpu, memory, trace, sizeof(trace))) {
            break;
        }
        ++executed;
        if (trace_enabled) {
            printf("#%" PRIu64 " %04X:%04X %s\n",
                   cpu.cycles, old_cs, old_ip, trace);
        }
    }

    x86_cpu_encode(&cpu, state);
    if (!write_exact_file(argv[1], state, sizeof(state)) ||
        !write_exact_file(argv[2], memory, sizeof(memory))) {
        return 1;
    }

    printf("executed=%" PRIu32 " cycles=%" PRIu64 " status=0x%02X CS:IP=%04X:%04X\n",
           executed, cpu.cycles, (unsigned)cpu.status, cpu.cs, cpu.ip);
    return 0;
}
