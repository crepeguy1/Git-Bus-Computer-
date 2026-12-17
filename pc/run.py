import argparse
import os
import struct
import subprocess
import tempfile
from pathlib import Path

from tools.bus import GitMotherboard

CPU_STATE_SIZE = 40
RAM_IMAGE_SIZE = 1 << 20
FLOPPY_IMAGE_SIZE = 1_474_560
CPU_STATE = struct.Struct("<14HQB3x")
STATUS_RUNNING = 0
STATUS_HALTED = 1
STATUS_FAULT = 0xFF
CPU_CHIP = "pc-cpu.bin"
RAM_CHIP = "pc-ram.bin"
FLOPPY_CHIP = "pc-floppy.img"


def encode_cpu_state(
    registers: tuple[int, ...],
    cycles: int,
    status: int = STATUS_RUNNING,
) -> bytes:
    if len(registers) != 14:
        raise ValueError("CPU state requires 14 register values")
    if not 0 <= cycles < 1 << 64:
        raise ValueError("cycle count must fit in an unsigned 64-bit integer")
    if status not in (STATUS_RUNNING, STATUS_HALTED, STATUS_FAULT):
        raise ValueError(f"invalid CPU status: {status}")
    return CPU_STATE.pack(*registers, cycles, status)


def decode_cpu_state(state: bytes) -> tuple[tuple[int, ...], int, int]:
    if len(state) != CPU_STATE_SIZE:
        raise ValueError(f"{CPU_CHIP} must be exactly {CPU_STATE_SIZE} bytes")
    values = CPU_STATE.unpack(state)
    registers = values[:14]
    cycles, status = values[14:]
    return registers, cycles, status


def create_demo_machine() -> tuple[bytes, bytes]:
    registers = (0,) * 8 + (0xFFFF, 0, 0, 0, 0, 0x0002)
    cpu_state = encode_cpu_state(registers, cycles=0)
    memory = bytearray(RAM_IMAGE_SIZE)
    memory[0xFFFF0:0xFFFF5] = bytes([0xEA, 0x00, 0x7C, 0x00, 0x00])
    memory[0x7C00:0x7C09] = bytes(
        [0xB8, 0x34, 0x12, 0x05, 0x01, 0x00, 0xF4, 0x90, 0x90]
    )
    return cpu_state, bytes(memory)


def create_boot_demo_machine() -> tuple[bytes, bytes, bytes]:
    cpu_state, initial_memory = create_demo_machine()
    memory = bytearray(initial_memory)
    memory[0xFFFF0:0xFFFF5] = bytes([0xEA, 0x00, 0x00, 0x00, 0xF0])
    memory[0xF0000:0xF001B] = bytes(
        [
            0xB8, 0x00, 0x00,       # MOV AX, 0
            0x8E, 0xC0,             # MOV ES, AX
            0xBB, 0x00, 0x7C,       # MOV BX, 0x7C00
            0xB8, 0x01, 0x02,       # MOV AX, 0x0201 (read one sector)
            0xB9, 0x01, 0x00,       # MOV CX, 0x0001 (CHS 0/0/1)
            0xBA, 0x00, 0x00,       # MOV DX, 0 (floppy 0)
            0xCD, 0x13,             # BIOS disk read
            0x72, 0x05,             # JC error
            0xEA, 0x00, 0x7C, 0, 0, # JMP 0000:7C00
            0xF4,                   # error: HLT
        ]
    )

    boot_sector = bytearray(512)
    boot_sector[:27] = bytes(
        [
            0xB8, 0x00, 0x00,       # MOV AX, 0
            0x8E, 0xC0,             # MOV ES, AX
            0xBB, 0x00, 0x7E,       # MOV BX, 0x7E00
            0xB8, 0x01, 0x02,       # MOV AX, 0x0201
            0xB9, 0x02, 0x00,       # MOV CX, 0x0002 (read sector 2)
            0xBA, 0x00, 0x00,       # MOV DX, 0
            0xCD, 0x13,
            0x72, 0x05,
            0xEA, 0x00, 0x7E, 0, 0,
            0xF4,
        ]
    )
    boot_sector[510:512] = b"\x55\xAA"
    payload = bytes([0xB8, 0x34, 0x12, 0x05, 0x01, 0x00, 0xF4])
    disk = bytearray(FLOPPY_IMAGE_SIZE)
    disk[:512] = boot_sector
    disk[512:512 + len(payload)] = payload
    return cpu_state, bytes(memory), bytes(disk)


def build_runner(output_path: Path) -> None:
    pc_dir = Path(__file__).resolve().parent
    command = [
        "gcc",
        "-std=c11",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I",
        str(pc_dir),
        str(pc_dir / "x86_cpu.c"),
        str(pc_dir / "runner.c"),
        "-o",
        str(output_path),
    ]
    try:
        result = subprocess.run(command, capture_output=True, text=True, check=True)
    except FileNotFoundError as exc:
        raise RuntimeError("GCC is required to build the x86 runner") from exc
    except subprocess.CalledProcessError as exc:
        raise RuntimeError(f"Could not build x86 runner:\n{exc.stderr}") from exc
    if result.stderr:
        print(result.stderr, end="")


def run_batch(
    motherboard: GitMotherboard,
    runner_path: Path,
    step_limit: int,
    trace: bool = False,
) -> tuple[str, str, int, int]:
    if step_limit < 1:
        raise ValueError("step_limit must be at least one")

    cpu_state = bytes(motherboard.read_chip(CPU_CHIP))
    memory = bytes(motherboard.read_chip(RAM_CHIP, fetch_first=False))
    disk = bytes(motherboard.read_chip(FLOPPY_CHIP, fetch_first=False))
    decode_cpu_state(cpu_state)
    if len(memory) != RAM_IMAGE_SIZE:
        raise ValueError(f"{RAM_CHIP} must be exactly {RAM_IMAGE_SIZE} bytes")
    if len(disk) != FLOPPY_IMAGE_SIZE:
        raise ValueError(f"{FLOPPY_CHIP} must be exactly {FLOPPY_IMAGE_SIZE} bytes")

    with tempfile.TemporaryDirectory(prefix="git-ram-pc-") as temp_dir:
        cpu_path = Path(temp_dir) / CPU_CHIP
        ram_path = Path(temp_dir) / RAM_CHIP
        disk_path = Path(temp_dir) / FLOPPY_CHIP
        cpu_path.write_bytes(cpu_state)
        ram_path.write_bytes(memory)
        disk_path.write_bytes(disk)

        command = [
            str(runner_path),
            str(cpu_path),
            str(ram_path),
            str(disk_path),
            str(step_limit),
        ]
        if trace:
            command.append("--trace")
        try:
            result = subprocess.run(command, capture_output=True, text=True, check=True)
        except subprocess.CalledProcessError as exc:
            raise RuntimeError(f"x86 runner failed:\n{exc.stderr}") from exc

        updated_cpu = cpu_path.read_bytes()
        updated_memory = ram_path.read_bytes()

    _, cycles, status = decode_cpu_state(updated_cpu)
    message = (
        f"[PC  #{cycles:08d}] EXECUTE up to {step_limit} instructions "
        f"status=0x{status:02X} -> {CPU_CHIP}, {RAM_CHIP}"
    )
    commit = motherboard.commit_chips(
        {CPU_CHIP: updated_cpu, RAM_CHIP: updated_memory},
        message,
    )
    return result.stdout, commit, cycles, status


def main() -> None:
    parser = argparse.ArgumentParser(description="Run the experimental x86 core on the Git bus.")
    parser.add_argument("--repo", default=".", help="Git checkout containing the bus remote")
    parser.add_argument("--branch", default="hw-bus", help="Git bus branch")
    parser.add_argument("--init-demo", action="store_true", help="Initialize the reset-vector demo")
    parser.add_argument(
        "--init-boot-demo",
        action="store_true",
        help="Initialize a boot sector and second-stage program on the Git floppy",
    )
    parser.add_argument("--steps", type=int, default=0, help="Maximum instructions to execute")
    parser.add_argument(
        "--batch-size",
        type=int,
        default=100,
        help="Instructions per Git snapshot; use 1 for per-instruction trace mode",
    )
    parser.add_argument("--trace", action="store_true", help="Print each executed instruction")
    args = parser.parse_args()

    if args.steps < 0:
        parser.error("--steps cannot be negative")
    if args.batch_size < 1:
        parser.error("--batch-size must be at least one")
    if args.trace and args.batch_size != 1:
        parser.error("--trace requires --batch-size 1 for cycle-by-cycle Git commits")
    if args.init_demo and args.init_boot_demo:
        parser.error("choose only one initialization option")
    if args.steps == 0 and not (args.init_demo or args.init_boot_demo):
        parser.error("specify --steps, an initialization option, or both")

    motherboard = GitMotherboard(repo_dir=os.path.abspath(args.repo), branch=args.branch)
    if args.init_demo:
        cpu_state, memory = create_demo_machine()
        commit = motherboard.commit_chips(
            {
                CPU_CHIP: cpu_state,
                RAM_CHIP: memory,
                FLOPPY_CHIP: bytes(FLOPPY_IMAGE_SIZE),
            },
            f"[PC BIOS] INITIALIZE reset-vector demo -> {CPU_CHIP}, {RAM_CHIP}",
        )
        print(f"Initialized x86 demo on origin/{args.branch} [{commit[:7]}]")
    if args.init_boot_demo:
        cpu_state, memory, disk = create_boot_demo_machine()
        commit = motherboard.commit_chips(
            {CPU_CHIP: cpu_state, RAM_CHIP: memory, FLOPPY_CHIP: disk},
            f"[PC BIOS] INITIALIZE Git-backed floppy boot demo",
        )
        print(f"Initialized x86 boot demo on origin/{args.branch} [{commit[:7]}]")

    if args.steps == 0:
        return

    with tempfile.TemporaryDirectory(prefix="git-ram-pc-runner-") as runner_dir:
        suffix = ".exe" if os.name == "nt" else ""
        runner_path = Path(runner_dir) / f"x86-runner{suffix}"
        build_runner(runner_path)

        remaining = args.steps
        while remaining:
            step_limit = min(remaining, args.batch_size)
            output, commit, cycles, status = run_batch(
                motherboard,
                runner_path,
                step_limit,
                trace=args.trace,
            )
            if output:
                print(output, end="")
            print(f"Committed PC snapshot at cycle {cycles} [{commit[:7]}]")
            remaining -= step_limit
            if status != STATUS_RUNNING:
                state_name = "halted" if status == STATUS_HALTED else "faulted"
                print(f"PC execution {state_name}.")
                break


if __name__ == "__main__":
    main()
