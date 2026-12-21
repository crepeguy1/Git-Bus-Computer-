"""Load, execute, and persist experimental 32-bit x86 code on the Git bus."""

import argparse
import mmap
import os
import struct
import subprocess
import tempfile
from pathlib import Path

from pc.hardware_profile import DISK_CAPACITY_BYTES, RAM_CAPACITY_BYTES
from pc.sparse_device import GitSparseDevice
from tools.bus import GitMotherboard

CPU_LEGACY_STATE_SIZE = 56
CPU_STATE_SIZE = 138
CPU_STATE_PREFIX = struct.Struct("<10IQB7x")
CPU_STATE_EXTENSION = struct.Struct("<IIH")
CPU_SEGMENT = struct.Struct("<HIIBB")
STATUS_RUNNING = 0
STATUS_HALTED = 1
STATUS_FAULT = 0xFF
CPU_CHIP = "ia32-cpu.bin"
RAM_DEVICE = "ram"
FIBONACCI_RESULT_ADDRESS = 0x300
FIBONACCI_RESULT_COUNT = 10
FIBONACCI_STEP_COUNT = 102
DISK_DEVICE = "disk"
DISK_SECTOR_SIZE = 512
KERNEL_DISK_OFFSET = DISK_SECTOR_SIZE
KERNEL_IMAGE_SIZE = DISK_SECTOR_SIZE
KERNEL_IMAGE_HEADER = struct.Struct("<8sII")
KERNEL_IMAGE_MAGIC = b"GITKERN1"
KERNEL_ENTRY_OFFSET = KERNEL_IMAGE_HEADER.size
KERNEL_LOAD_ADDRESS = 0x10000
KERNEL_RESULT_ADDRESS = 0x300
KERNEL_RESULT_VALUE = 0xC0DEF00D
DEFAULT_SEGMENTS = (
    (0, 0, 0xFFFFFFFF, 0x9B, 0xC0),
    (0, 0, 0xFFFFFFFF, 0x93, 0xC0),
    (0, 0, 0xFFFFFFFF, 0x93, 0xC0),
    (0, 0, 0xFFFFFFFF, 0x93, 0xC0),
    (0, 0, 0xFFFFFFFF, 0x93, 0xC0),
    (0, 0, 0xFFFFFFFF, 0x93, 0xC0),
)


def encode_cpu_state(
    registers: tuple[int, ...],
    eip: int,
    eflags: int = 0x02,
    cycles: int = 0,
    status: int = STATUS_RUNNING,
    cr0: int = 0x10,
    gdtr_base: int = 0,
    gdtr_limit: int = 0,
    segments: tuple[tuple[int, int, int, int, int], ...] = DEFAULT_SEGMENTS,
) -> bytes:
    """Pack registers in the byte layout shared with ``ia32_cpu.c``."""
    if len(registers) != 8:
        raise ValueError("CPU state requires eight 32-bit general registers")
    values = (*registers, eip, eflags)
    if any(not 0 <= value < 1 << 32 for value in values):
        raise ValueError("registers, EIP, and EFLAGS must fit in unsigned 32-bit integers")
    if not 0 <= cycles < 1 << 64:
        raise ValueError("cycle count must fit in an unsigned 64-bit integer")
    if status not in (STATUS_RUNNING, STATUS_HALTED, STATUS_FAULT):
        raise ValueError(f"invalid CPU status: {status}")
    if not 0 <= cr0 < 1 << 32 or not 0 <= gdtr_base < 1 << 32:
        raise ValueError("CR0 and GDTR base must fit in unsigned 32-bit integers")
    if not 0 <= gdtr_limit < 1 << 16:
        raise ValueError("GDTR limit must fit in an unsigned 16-bit integer")
    if len(segments) != 6:
        raise ValueError("CPU state requires six segment-cache entries")

    extension = CPU_STATE_EXTENSION.pack(cr0, gdtr_base, gdtr_limit)
    segment_state = b"".join(CPU_SEGMENT.pack(*segment) for segment in segments)
    state = CPU_STATE_PREFIX.pack(*values, cycles, status) + extension + segment_state
    if len(state) != CPU_STATE_SIZE:
        raise AssertionError("incorrect IA-32 state encoding size")
    return state


def decode_cpu_state(state: bytes) -> tuple[tuple[int, ...], int, int, int, int]:
    if len(state) not in (CPU_LEGACY_STATE_SIZE, CPU_STATE_SIZE):
        raise ValueError(
            f"{CPU_CHIP} must be exactly {CPU_LEGACY_STATE_SIZE} or {CPU_STATE_SIZE} bytes"
        )
    values = CPU_STATE_PREFIX.unpack(state[:CPU_LEGACY_STATE_SIZE])
    return values[:8], values[8], values[9], values[10], values[11]


def upgrade_cpu_state(state: bytes) -> bytes:
    decode_cpu_state(state)
    if len(state) == CPU_STATE_SIZE:
        return state
    legacy = CPU_STATE_PREFIX.unpack(state)
    return encode_cpu_state(
        legacy[:8],
        eip=legacy[8],
        eflags=legacy[9],
        cycles=legacy[10],
        status=legacy[11],
    )


def parse_guest_address(value: str) -> int:
    try:
        address = int(value, 0)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("address must be an integer (decimal or 0x-prefixed)") from exc
    if not 0 <= address < 1 << 32:
        raise argparse.ArgumentTypeError("address must fit in an unsigned 32-bit integer")
    return address


def create_demo_machine() -> tuple[bytes, bytes]:
    cpu_state = encode_cpu_state((0,) * 8, eip=0)
    program = bytes(
        [
            0xB8, 0x78, 0x56, 0x34, 0x12,  # MOV EAX, 0x12345678
            0xBB, 0x00, 0x10, 0x00, 0x00,  # MOV EBX, 0x1000
            0x89, 0x03,                    # MOV [EBX], EAX
            0xB8, 0x00, 0x00, 0x00, 0x00,  # MOV EAX, 0
            0x8B, 0x03,                    # MOV EAX, [EBX]
            0xF4,                          # HLT
        ]
    )
    return cpu_state, program


def create_protected_fibonacci_machine() -> tuple[bytes, bytes]:
    cpu_state = encode_cpu_state((0,) * 8, eip=0)
    program = bytearray(
        [
            0x0F, 0x01, 0x15, 0x80, 0x00, 0x00, 0x00,  # LGDT [0x80]
            0xB8, 0x01, 0x00, 0x00, 0x00,              # MOV EAX, 1
            0x0F, 0x22, 0xC0,                          # MOV CR0, EAX
            0xEA, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00,  # JMP far, patched below
        ]
    )
    protected_entry = len(program)
    struct.pack_into("<I", program, 16, protected_entry)
    program.extend(
        [
            0xB8, 0x10, 0x00, 0x00, 0x00,              # MOV EAX, data selector
            0x8E, 0xD8,                                # MOV DS, AX
            0x8E, 0xD0,                                # MOV SS, AX
            0xB8, 0x00, 0x00, 0x00, 0x00,              # MOV EAX, 0
            0xBB, 0x01, 0x00, 0x00, 0x00,              # MOV EBX, 1
            0xB9, 0x00, 0x00, 0x00, 0x00,              # MOV ECX, 0
            0xBF, 0x00, 0x03, 0x00, 0x00,              # MOV EDI, 0x300
            0x89, 0x07,                                # loop: MOV [EDI], EAX
            0x83, 0xC7, 0x04,                          # ADD EDI, 4
            0x89, 0xDA,                                # MOV EDX, EBX
            0x01, 0xD8,                                # ADD EAX, EBX
            0x89, 0xC3,                                # MOV EBX, EAX
            0x89, 0xD0,                                # MOV EAX, EDX
            0x41,                                      # INC ECX
            0x83, 0xF9, FIBONACCI_RESULT_COUNT,        # CMP ECX, 10
            0x75, 0xED,                                # JNZ loop
            0xF4,                                      # HLT
        ]
    )

    memory = bytearray(0x118)
    memory[:len(program)] = program
    memory[0x80:0x86] = struct.pack("<HI", 0x17, 0x100)
    _write_gdt_descriptor(memory, 0x108, 0, 0xFFFFF, 0x9A, 0xC0)
    _write_gdt_descriptor(memory, 0x110, 0, 0xFFFFF, 0x92, 0xC0)
    return cpu_state, bytes(memory)


def create_git_kernel_demo_image() -> bytes:
    image = bytearray(KERNEL_IMAGE_SIZE)
    program = bytearray(
        [
            0x0F, 0x01, 0x15, 0, 0, 0, 0,             # LGDT [patched address]
            0xB8, 0x11, 0x00, 0x00, 0x00,             # MOV EAX, CR0.PE | ET
            0x0F, 0x22, 0xC0,                         # MOV CR0, EAX
            0xEA, 0, 0, 0, 0, 0x08, 0,               # JMP far, patched below
        ]
    )
    protected_entry = KERNEL_ENTRY_OFFSET + len(program)
    struct.pack_into("<I", program, 3, KERNEL_LOAD_ADDRESS + 0x80)
    struct.pack_into("<I", program, 16, KERNEL_LOAD_ADDRESS + protected_entry)
    program.extend(
        [
            0xB8, 0x10, 0x00, 0x00, 0x00,             # MOV EAX, data selector
            0x8E, 0xD8,                               # MOV DS, AX
            0x8E, 0xD0,                               # MOV SS, AX
            0xB8, 0x0D, 0xF0, 0xDE, 0xC0,             # MOV EAX, result marker
            0xA3, 0x00, 0x03, 0x00, 0x00,             # MOV [0x300], EAX
            0xF4,                                     # HLT
        ]
    )
    image[:KERNEL_IMAGE_HEADER.size] = KERNEL_IMAGE_HEADER.pack(
        KERNEL_IMAGE_MAGIC,
        KERNEL_ENTRY_OFFSET,
        KERNEL_IMAGE_SIZE,
    )
    image[KERNEL_ENTRY_OFFSET : KERNEL_ENTRY_OFFSET + len(program)] = program
    image[0x80:0x86] = struct.pack("<HI", 0x17, KERNEL_LOAD_ADDRESS + 0x100)
    _write_gdt_descriptor(image, 0x108, 0, 0xFFFFF, 0x9A, 0xC0)
    _write_gdt_descriptor(image, 0x110, 0, 0xFFFFF, 0x92, 0xC0)
    return bytes(image)


def _write_gdt_descriptor(
    memory: bytearray,
    address: int,
    base: int,
    limit: int,
    access: int,
    flags: int,
) -> None:
    memory[address:address + 8] = struct.pack(
        "<HHBBBB",
        limit & 0xFFFF,
        base & 0xFFFF,
        (base >> 16) & 0xFF,
        access,
        ((limit >> 16) & 0x0F) | flags,
        (base >> 24) & 0xFF,
    )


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
        str(pc_dir / "ia32_cpu.c"),
        str(pc_dir / "ia32_runner.c"),
        "-o",
        str(output_path),
    ]
    try:
        result = subprocess.run(command, capture_output=True, text=True, check=True)
    except FileNotFoundError as exc:
        raise RuntimeError("GCC is required to build the IA-32 runner") from exc
    except subprocess.CalledProcessError as exc:
        raise RuntimeError(f"Could not build IA-32 runner:\n{exc.stderr}") from exc
    if result.stderr:
        print(result.stderr, end="")


def initialize_demo(motherboard: GitMotherboard) -> str:
    cpu_state, program = create_demo_machine()
    ram = GitSparseDevice(motherboard, RAM_DEVICE, RAM_CAPACITY_BYTES)
    ram.write(0, program)
    commit = ram.commit(
        "[IA32 BIOS] INITIALIZE flat-mode test program",
        {CPU_CHIP: cpu_state},
    )
    if commit is None:
        raise RuntimeError("Demo initialization produced no Git changes")
    return commit


def initialize_protected_fibonacci(motherboard: GitMotherboard) -> str:
    cpu_state, memory = create_protected_fibonacci_machine()
    ram = GitSparseDevice(motherboard, RAM_DEVICE, RAM_CAPACITY_BYTES)
    ram.write(0, memory)
    commit = ram.commit(
        "[IA32 BIOS] INITIALIZE protected-mode Fibonacci program",
        {CPU_CHIP: cpu_state},
    )
    if commit is None:
        raise RuntimeError("Protected-mode Fibonacci initialization produced no Git changes")
    return commit


def initialize_git_kernel_demo(motherboard: GitMotherboard) -> str:
    image = create_git_kernel_demo_image()
    disk = GitSparseDevice(motherboard, DISK_DEVICE, DISK_CAPACITY_BYTES)
    disk.write(KERNEL_DISK_OFFSET, image)
    commit = disk.commit("[IA32 BIOS] STORE test kernel on Git-backed disk")
    if commit is None:
        raise RuntimeError("Kernel disk initialization produced no Git changes")
    return commit


def boot_git_kernel_demo(motherboard: GitMotherboard) -> str:
    disk = GitSparseDevice(motherboard, DISK_DEVICE, DISK_CAPACITY_BYTES)
    header = disk.read(KERNEL_DISK_OFFSET, KERNEL_IMAGE_HEADER.size)
    magic, entry_offset, image_size = KERNEL_IMAGE_HEADER.unpack(header)
    if magic != KERNEL_IMAGE_MAGIC:
        raise ValueError("Git-backed disk does not contain the test kernel image")
    if image_size != KERNEL_IMAGE_SIZE:
        raise ValueError(f"test kernel image must be exactly {KERNEL_IMAGE_SIZE} bytes")
    if not KERNEL_IMAGE_HEADER.size <= entry_offset < image_size:
        raise ValueError("test kernel entry point is outside its disk image")
    if image_size > RAM_CAPACITY_BYTES - KERNEL_LOAD_ADDRESS:
        raise ValueError("test kernel image does not fit in guest RAM")

    image = disk.read(KERNEL_DISK_OFFSET, image_size)
    cpu_state = encode_cpu_state(
        (0,) * 8,
        eip=KERNEL_LOAD_ADDRESS + entry_offset,
    )
    ram = GitSparseDevice(motherboard, RAM_DEVICE, RAM_CAPACITY_BYTES)
    ram.write(KERNEL_LOAD_ADDRESS, image)
    commit = ram.commit(
        f"[IA32 BIOS] BOOT Git-backed kernel at 0x{KERNEL_LOAD_ADDRESS:08X}",
        {CPU_CHIP: cpu_state},
    )
    if commit is None:
        raise RuntimeError("Kernel boot produced no Git changes")
    return commit


def initialize_raw_binary(
    motherboard: GitMotherboard,
    program: bytes,
    load_address: int,
    entry_address: int,
) -> str:
    if not program:
        raise ValueError("raw binary must not be empty")
    if program.startswith(b"MZ"):
        raise ValueError("MZ/PE executables are not supported by the raw flat-binary loader")
    if load_address < 0 or len(program) > RAM_CAPACITY_BYTES - load_address:
        raise ValueError("raw binary does not fit in guest RAM at the selected load address")
    if not load_address <= entry_address < load_address + len(program):
        raise ValueError("entry address must point inside the loaded raw binary")

    cpu_state = encode_cpu_state((0,) * 8, eip=entry_address)
    ram = GitSparseDevice(motherboard, RAM_DEVICE, RAM_CAPACITY_BYTES)
    ram.write(load_address, program)
    commit = ram.commit(
        f"[IA32 BIOS] LOAD raw flat binary at 0x{load_address:08X}",
        {CPU_CHIP: cpu_state},
    )
    if commit is None:
        raise RuntimeError("Raw binary initialization produced no Git changes")
    return commit


def run_batch(
    motherboard: GitMotherboard,
    runner_path: Path,
    step_limit: int,
    trace: bool = False,
) -> tuple[str, str, int, int]:
    """Run from a contiguous RAM image, then commit only pages changed by the CPU."""
    if step_limit < 1:
        raise ValueError("step_limit must be at least one")

    # CPU execution needs contiguous RAM; GitSparseDevice stores its changed pages.
    cpu_state = upgrade_cpu_state(bytes(motherboard.read_chip(CPU_CHIP)))
    _, _, _, _, status = decode_cpu_state(cpu_state)
    if status != STATUS_RUNNING:
        raise ValueError(f"IA-32 CPU is not running (status=0x{status:02X})")

    ram = GitSparseDevice(motherboard, RAM_DEVICE, RAM_CAPACITY_BYTES)
    memory_image = ram.read_image()
    with tempfile.TemporaryDirectory(prefix="git-ram-ia32-") as temp_dir:
        cpu_path = Path(temp_dir) / CPU_CHIP
        ram_path = Path(temp_dir) / "ram-image.bin"
        cpu_path.write_bytes(cpu_state)
        ram_path.write_bytes(memory_image)
        del memory_image

        command = [str(runner_path), str(cpu_path), str(ram_path), str(step_limit)]
        if trace:
            command.append("--trace")
        try:
            result = subprocess.run(command, capture_output=True, text=True, check=True)
        except subprocess.CalledProcessError as exc:
            raise RuntimeError(f"IA-32 runner failed:\n{exc.stderr}") from exc

        updated_cpu = cpu_path.read_bytes()
        # Compare the resulting image to the fetched pages to keep zero pages sparse.
        with open(ram_path, "rb") as ram_file:
            with mmap.mmap(ram_file.fileno(), 0, access=mmap.ACCESS_READ) as updated_memory:
                ram.update_from_image(updated_memory)

    _, _, _, cycles, status = decode_cpu_state(updated_cpu)
    message = (
        f"[IA32 #{cycles:08d}] EXECUTE up to {step_limit} instructions "
        f"status=0x{status:02X} -> {CPU_CHIP}, pc/ram pages"
    )
    commit = ram.commit(message, {CPU_CHIP: updated_cpu})
    if commit is None:
        raise RuntimeError("CPU batch produced no Git changes")
    return result.stdout, commit, cycles, status


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Run the experimental 32-bit x86 subset on the Git bus."
    )
    parser.add_argument("--repo", default=".", help="Git checkout containing the bus remote")
    parser.add_argument("--branch", default="hw-bus", help="Git bus branch")
    parser.add_argument("--init-demo", action="store_true", help="Initialize the test program")
    parser.add_argument(
        "--init-protected-fibonacci",
        action="store_true",
        help="Initialize a protected-mode Fibonacci workload",
    )
    parser.add_argument(
        "--init-kernel-demo",
        action="store_true",
        help="Store a protected-mode test kernel on the Git-backed disk",
    )
    parser.add_argument(
        "--boot-kernel-demo",
        action="store_true",
        help="Load the test kernel from the Git-backed disk into guest RAM",
    )
    parser.add_argument(
        "--load-raw",
        type=Path,
        help="Load a local raw 32-bit flat binary (not an EXE or operating-system image)",
    )
    parser.add_argument(
        "--load-address",
        type=parse_guest_address,
        help="Guest RAM address for --load-raw (default: 0x1000)",
    )
    parser.add_argument(
        "--entry",
        type=parse_guest_address,
        help="Absolute guest entry address inside the raw binary (default: load address)",
    )
    parser.add_argument("--steps", type=int, default=0, help="Maximum instructions to execute")
    parser.add_argument(
        "--batch-size",
        type=int,
        default=100,
        help="Instructions per Git snapshot",
    )
    parser.add_argument("--trace", action="store_true", help="Trace every executed instruction")
    args = parser.parse_args()

    if args.steps < 0:
        parser.error("--steps cannot be negative")
    if args.batch_size < 1:
        parser.error("--batch-size must be at least one")
    initialization_options = (
        args.init_demo,
        args.init_protected_fibonacci,
        args.init_kernel_demo,
        args.boot_kernel_demo,
        args.load_raw is not None,
    )
    if sum(initialization_options) > 1:
        parser.error("choose only one initialization option")
    if args.load_raw is None and (args.load_address is not None or args.entry is not None):
        parser.error("--load-address and --entry require --load-raw")
    if args.steps == 0 and not any(initialization_options):
        parser.error("specify --steps, an initialization option, or both")

    motherboard = GitMotherboard(repo_dir=os.path.abspath(args.repo), branch=args.branch)
    if args.init_demo:
        commit = initialize_demo(motherboard)
        print(f"Initialized IA-32 demo on origin/{args.branch} [{commit[:7]}]")
    if args.init_protected_fibonacci:
        commit = initialize_protected_fibonacci(motherboard)
        print(f"Initialized protected-mode Fibonacci on origin/{args.branch} [{commit[:7]}]")
    if args.init_kernel_demo:
        commit = initialize_git_kernel_demo(motherboard)
        print(f"Stored test kernel on Git-backed disk on origin/{args.branch} [{commit[:7]}]")
    if args.boot_kernel_demo:
        try:
            commit = boot_git_kernel_demo(motherboard)
        except ValueError as exc:
            parser.error(str(exc))
        print(f"Booted test kernel from Git-backed disk on origin/{args.branch} [{commit[:7]}]")
    if args.load_raw is not None:
        load_address = args.load_address if args.load_address is not None else 0x1000
        entry_address = args.entry if args.entry is not None else load_address
        if load_address >= RAM_CAPACITY_BYTES:
            parser.error("load address must be inside guest RAM")
        max_image_size = RAM_CAPACITY_BYTES - load_address
        try:
            with args.load_raw.open("rb") as image_file:
                program = image_file.read(max_image_size + 1)
        except OSError as exc:
            parser.error(f"cannot read raw binary {args.load_raw}: {exc}")
        if len(program) > max_image_size:
            parser.error("raw binary does not fit in guest RAM at the selected load address")
        try:
            commit = initialize_raw_binary(
                motherboard,
                program,
                load_address,
                entry_address,
            )
        except ValueError as exc:
            parser.error(str(exc))
        print(f"Loaded raw binary at 0x{load_address:08X} on origin/{args.branch} [{commit[:7]}]")

    if args.steps == 0:
        return

    with tempfile.TemporaryDirectory(prefix="git-ram-ia32-runner-") as runner_dir:
        suffix = ".exe" if os.name == "nt" else ""
        runner_path = Path(runner_dir) / f"ia32-runner{suffix}"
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
            print(f"Committed IA-32 snapshot at cycle {cycles} [{commit[:7]}]")
            remaining -= step_limit
            if status != STATUS_RUNNING:
                state_name = "halted" if status == STATUS_HALTED else "faulted"
                print(f"IA-32 execution {state_name}.")
                break


if __name__ == "__main__":
    main()
