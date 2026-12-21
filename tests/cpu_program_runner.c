/* Run the simple 8-bit CPU against temporary RAM for integration tests. */
#include "../cpu/cpu.h"

#include <stdio.h>
#include <stdlib.h>

#define PROGRAM_ADDRESS 0x0200
#define MAX_STEPS 1000

_Static_assert(sizeof(CpuState) == 16, "cpu.bin must be 16 bytes");

static int copy_program(const char *path, uint8_t *ram) {
    FILE *program = fopen(path, "rb");
    if (program == NULL) {
        perror(path);
        return 0;
    }

    if (fseek(program, 0, SEEK_END) != 0) {
        perror("fseek");
        fclose(program);
        return 0;
    }
    long length = ftell(program);
    if (length < 0 || length > RAM_SIZE - PROGRAM_ADDRESS ||
        fseek(program, 0, SEEK_SET) != 0) {
        fprintf(stderr, "Invalid program image size\n");
        fclose(program);
        return 0;
    }

    size_t read_count = fread(ram + PROGRAM_ADDRESS, 1, (size_t)length, program);
    int ok = read_count == (size_t)length && !ferror(program);
    if (fclose(program) != 0) {
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "Failed to read program image\n");
    }
    return ok;
}

static int write_image(const char *path, const uint8_t *image, size_t size) {
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        perror(path);
        return 0;
    }
    int ok = fwrite(image, 1, size, file) == size;
    if (fclose(file) != 0) {
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "Failed to write %s\n", path);
    }
    return ok;
}

int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <program.bin> <ram-out.bin> <cpu-out.bin>\n", argv[0]);
        return 2;
    }

    CpuState cpu = {0};
    uint8_t ram[RAM_SIZE] = {0};
    uint8_t vram[VRAM_SIZE] = {0};
    uint8_t io[IO_SIZE] = {0};
    cpu.pc = PROGRAM_ADDRESS;
    cpu.sp = 0x01FF;
    cpu.status = STATUS_RUNNING;

    if (!copy_program(argv[1], ram)) {
        return 1;
    }

    char trace[128] = {0};
    for (unsigned step = 0; step < MAX_STEPS && cpu.status == STATUS_RUNNING; ++step) {
        cpu_step(&cpu, ram, vram, io, trace, sizeof(trace));
    }
    if (cpu.status != STATUS_HALTED) {
        fprintf(stderr, "Program did not halt: status=0x%02X, PC=0x%04X, %s\n",
                cpu.status, cpu.pc, trace);
        return 1;
    }

    if (!write_image(argv[2], ram, sizeof(ram)) ||
        !write_image(argv[3], (const uint8_t *)&cpu, sizeof(cpu))) {
        return 1;
    }

    printf("HALTED after %u instructions; PC=0x%04X\n", cpu.cycles, cpu.pc);
    return 0;
}
