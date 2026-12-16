import argparse
import os
import struct
import subprocess
import tempfile
from pathlib import Path

from tools.bus import GitMotherboard

CPU_STATE_SIZE = 40
RAM_IMAGE_SIZE = 1 << 20
CPU_STATE = struct.Struct("<14HQB3x")
STATUS_RUNNING = 0
STATUS_HALTED = 1
STATUS_FAULT = 0xFF
CPU_CHIP = "pc-cpu.bin"
RAM_CHIP = "pc-ram.bin"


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
    decode_cpu_state(cpu_state)
    if len(memory) != RAM_IMAGE_SIZE:
        raise ValueError(f"{RAM_CHIP} must be exactly {RAM_IMAGE_SIZE} bytes")

    with tempfile.TemporaryDirectory(prefix="git-ram-pc-") as temp_dir:
        cpu_path = Path(temp_dir) / CPU_CHIP
        ram_path = Path(temp_dir) / RAM_CHIP
        cpu_path.write_bytes(cpu_state)
        ram_path.write_bytes(memory)

        command = [str(runner_path), str(cpu_path), str(ram_path), str(step_limit)]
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
    if args.steps == 0 and not args.init_demo:
        parser.error("specify --steps, --init-demo, or both")

    motherboard = GitMotherboard(repo_dir=os.path.abspath(args.repo), branch=args.branch)
    if args.init_demo:
        cpu_state, memory = create_demo_machine()
        commit = motherboard.commit_chips(
            {CPU_CHIP: cpu_state, RAM_CHIP: memory},
            f"[PC BIOS] INITIALIZE reset-vector demo -> {CPU_CHIP}, {RAM_CHIP}",
        )
        print(f"Initialized x86 demo on origin/{args.branch} [{commit[:7]}]")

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
