"""Flash and run a short Fibonacci program on the original Git-backed 8-bit CPU."""

from emulator import TinyGitCPU
from git_ram import GitBusRAM


def main() -> None:
    ram = GitBusRAM(
        filename="ram.bin",
        size_bytes=16384,
        repo_dir=".",
        branch="ram-bus",
        pull_on_read=False,
    )

    cpu = TinyGitCPU(ram)

    # Bytecode program: computes Fibonacci sequence (1, 1, 2, 3, 5) into RAM[0x80..0x84]
    # Data addresses: 0x40 = a (1), 0x41 = b (1), 0x42 = temp
    program = bytes([
        cpu.OP_LOAD, 0x40, cpu.OP_OUT, 0x00,   # OUT[0] = 1
        cpu.OP_LOAD, 0x41, cpu.OP_OUT, 0x01,   # OUT[1] = 1

        # Next fib: temp = a + b; a = b; b = temp
        cpu.OP_LOAD, 0x40, cpu.OP_ADD, 0x41, cpu.OP_STORE, 0x42,
        cpu.OP_LOAD, 0x41, cpu.OP_STORE, 0x40,
        cpu.OP_LOAD, 0x42, cpu.OP_STORE, 0x41, cpu.OP_OUT, 0x02,  # OUT[2] = 2

        cpu.OP_LOAD, 0x40, cpu.OP_ADD, 0x41, cpu.OP_STORE, 0x42,
        cpu.OP_LOAD, 0x41, cpu.OP_STORE, 0x40,
        cpu.OP_LOAD, 0x42, cpu.OP_STORE, 0x41, cpu.OP_OUT, 0x03,  # OUT[3] = 3

        cpu.OP_LOAD, 0x40, cpu.OP_ADD, 0x41, cpu.OP_OUT, 0x04,    # OUT[4] = 5
        cpu.OP_HALT,
    ])

    cpu.flash_program(program, initial_data=bytes([1, 1, 0]))
    cpu.run()

    result = list(ram.read(0x0080, 5))
    print("\nFinal output read from Git-populated ram.bin @ 0x0080:", result)


if __name__ == "__main__":
    main()
