/* File-based harness that runs a bounded IA-32 batch and writes its state back. */
#include "ia32_cpu.h"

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

    uint8_t state[IA32_CPU_STATE_SIZE];
    uint8_t *memory = malloc(IA32_MEMORY_SIZE);
    if (memory == NULL) {
        fprintf(stderr, "Could not allocate %u bytes of guest RAM\n", IA32_MEMORY_SIZE);
        return 1;
    }

    IA32Cpu cpu;
    if (!read_exact_file(argv[1], state, sizeof(state)) ||
        !read_exact_file(argv[2], memory, IA32_MEMORY_SIZE)) {
        free(memory);
        return 1;
    }
    if (!ia32_cpu_decode(&cpu, state, sizeof(state))) {
        fprintf(stderr, "Invalid CPU status byte in %s\n", argv[1]);
        free(memory);
        return 1;
    }

    uint32_t executed = 0;
    while (executed < steps && cpu.status == IA32_STATUS_RUNNING) {
        uint32_t old_eip = cpu.eip;
        char trace[128];
        if (!ia32_step(&cpu, memory, IA32_MEMORY_SIZE, trace, sizeof(trace))) {
            break;
        }
        ++executed;
        if (trace_enabled) {
            printf("#%" PRIu64 " %08" PRIX32 " %s\n", cpu.cycles, old_eip, trace);
        }
    }

    ia32_cpu_encode(&cpu, state);
    int ok = write_exact_file(argv[1], state, sizeof(state)) &&
             write_exact_file(argv[2], memory, IA32_MEMORY_SIZE);
    if (ok) {
        printf("executed=%" PRIu32 " cycles=%" PRIu64 " status=0x%02X "
               "EIP=%08" PRIX32 " EAX=%08" PRIX32 "\n",
               executed, cpu.cycles, (unsigned)cpu.status, cpu.eip, cpu.regs[0]);
    }
    free(memory);
    return ok ? 0 : 1;
}
