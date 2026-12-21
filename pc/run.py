"""Initialize and run the real-mode x86 PC against Git-backed chip images."""

import argparse
import os
import re
import struct
import subprocess
import tempfile
from pathlib import Path

from pc.hardware_profile import DISK_CAPACITY_BYTES, RAM_CAPACITY_BYTES
from pc.run_ia32 import CPU_CHIP as IA32_CPU_CHIP
from pc.run_ia32 import encode_cpu_state as encode_ia32_cpu_state
from pc.sparse_device import GitSparseDevice
from tools.bus import GitMotherboard

CPU_LEGACY_STATE_SIZE = 40
CPU_STATE_SIZE = 54
RAM_IMAGE_SIZE = 1 << 20
FLOPPY_IMAGE_SIZE = 1_474_560
# The 14 words are AX..DI, CS/DS/SS/ES, IP, and FLAGS, followed by cycles/status.
CPU_STATE_PREFIX = struct.Struct("<14HQB3x")
CPU_STATE_EXTENSION = struct.Struct("<IIHI")
STATUS_RUNNING = 0
STATUS_HALTED = 1
STATUS_HANDOFF = 2
STATUS_DISK_REQUEST = 3
STATUS_FAULT = 0xFF
BIOS_DISK_VECTOR = 0xF1
BIOS_VIDEO_SERVICE_VECTOR = 0xF0
BIOS_VIDEO_HANDLER_OFFSET = 0x0120
DISK_DEVICE = "disk"
DISK_SECTOR_SIZE = 512
HDD_HEAD_COUNT = 255
HDD_SECTORS_PER_TRACK = 63
HDD_KERNEL_OFFSET = DISK_SECTOR_SIZE
CPU_CHIP = "pc-cpu.bin"
RAM_CHIP = "pc-ram.bin"
FLOPPY_CHIP = "pc-floppy.img"


def encode_cpu_state(
    registers: tuple[int, ...],
    cycles: int,
    status: int = STATUS_RUNNING,
    cr0: int = 0x10,
    gdtr_base: int = 0,
    gdtr_limit: int = 0,
    handoff_eip: int = 0,
) -> bytes:
    if len(registers) != 14:
        raise ValueError("CPU state requires 14 register values")
    if not 0 <= cycles < 1 << 64:
        raise ValueError("cycle count must fit in an unsigned 64-bit integer")
    if status not in (
        STATUS_RUNNING,
        STATUS_HALTED,
        STATUS_HANDOFF,
        STATUS_DISK_REQUEST,
        STATUS_FAULT,
    ):
        raise ValueError(f"invalid CPU status: {status}")
    if not 0 <= cr0 < 1 << 32 or not 0 <= gdtr_base < 1 << 32:
        raise ValueError("CR0 and GDTR base must fit in unsigned 32-bit integers")
    if not 0 <= gdtr_limit < 1 << 16:
        raise ValueError("GDTR limit must fit in an unsigned 16-bit integer")
    if not 0 <= handoff_eip < 1 << 32:
        raise ValueError("handoff EIP must fit in an unsigned 32-bit integer")
    return (
        CPU_STATE_PREFIX.pack(*registers, cycles, status)
        + CPU_STATE_EXTENSION.pack(cr0, gdtr_base, gdtr_limit, handoff_eip)
    )


def decode_cpu_state(state: bytes) -> tuple[tuple[int, ...], int, int]:
    if len(state) not in (CPU_LEGACY_STATE_SIZE, CPU_STATE_SIZE):
        raise ValueError(
            f"{CPU_CHIP} must be exactly {CPU_LEGACY_STATE_SIZE} or {CPU_STATE_SIZE} bytes"
        )
    values = CPU_STATE_PREFIX.unpack(state[:CPU_LEGACY_STATE_SIZE])
    registers = values[:14]
    cycles, status = values[14:]
    return registers, cycles, status


def upgrade_cpu_state(state: bytes) -> bytes:
    registers, cycles, status = decode_cpu_state(state)
    if len(state) == CPU_STATE_SIZE:
        return state
    return encode_cpu_state(registers, cycles, status)


def decode_cpu_extension(state: bytes) -> tuple[int, int, int, int]:
    if len(state) == CPU_LEGACY_STATE_SIZE:
        return 0x10, 0, 0, 0
    return CPU_STATE_EXTENSION.unpack(state[CPU_LEGACY_STATE_SIZE:])


def _read_gdt_segment(
    memory: bytes,
    selector: int,
    gdtr_base: int,
    gdtr_limit: int,
) -> tuple[int, int, int, int, int]:
    if (selector & 0x4) != 0:
        raise ValueError("LDT selectors are not supported during CPU handoff")
    entry_offset = selector & 0xFFF8
    if entry_offset > gdtr_limit or gdtr_limit - entry_offset < 7:
        raise ValueError(f"selector 0x{selector:04X} is outside the loaded GDT")
    address = gdtr_base + entry_offset
    if address + 8 > len(memory):
        raise ValueError("GDT descriptor exceeds real-mode memory")
    descriptor = memory[address:address + 8]
    limit = int.from_bytes(descriptor[0:2], "little") | ((descriptor[6] & 0x0F) << 16)
    base = (
        descriptor[2]
        | (descriptor[3] << 8)
        | (descriptor[4] << 16)
        | (descriptor[7] << 24)
    )
    flags = descriptor[6] & 0xF0
    if flags & 0x80:
        limit = (limit << 12) | 0xFFF
    return selector, base, limit, descriptor[5], flags


def _create_ia32_handoff_state(cpu_state: bytes, memory: bytes) -> bytes:
    """Translate the saved 16-bit registers and GDT into the IA-32 CPU format."""
    registers, cycles, status = decode_cpu_state(cpu_state)
    if status != STATUS_HANDOFF:
        raise ValueError("16-bit CPU state is not at a protected-mode handoff")
    cr0, gdtr_base, gdtr_limit, handoff_eip = decode_cpu_extension(cpu_state)

    cs = _read_gdt_segment(memory, registers[8], gdtr_base, gdtr_limit)
    ds = (registers[9], registers[9] << 4, 0xFFFF, 0x93, 0)
    ss = (registers[10], registers[10] << 4, 0xFFFF, 0x93, 0)
    es = (registers[11], registers[11] << 4, 0xFFFF, 0x93, 0)
    fs = (0, 0, 0xFFFF, 0x93, 0)
    gs = (0, 0, 0xFFFF, 0x93, 0)
    return encode_ia32_cpu_state(
        tuple(registers[:8]),
        eip=handoff_eip,
        eflags=registers[13],
        cycles=cycles,
        cr0=cr0,
        gdtr_base=gdtr_base,
        gdtr_limit=gdtr_limit,
        segments=(cs, ds, es, ss, fs, gs),
    )


def create_demo_machine() -> tuple[bytes, bytes]:
    registers = (0,) * 8 + (0xFFFF, 0, 0, 0, 0, 0x0002)
    cpu_state = encode_cpu_state(registers, cycles=0)
    memory = bytearray(RAM_IMAGE_SIZE)
    memory[0xFFFF0:0xFFFF5] = bytes([0xEA, 0x00, 0x7C, 0x00, 0x00])
    memory[0x7C00:0x7C09] = bytes(
        [0xB8, 0x34, 0x12, 0x05, 0x01, 0x00, 0xF4, 0x90, 0x90]
    )
    return cpu_state, bytes(memory)


def create_boot_demo_machine() -> tuple[bytes, bytes, bytes, bytes]:
    """Build reset-vector firmware, interrupt stubs, a floppy, and a tiny kernel."""
    cpu_state, initial_memory = create_demo_machine()
    memory = bytearray(initial_memory)
    memory[0xFFFF0:0xFFFF5] = bytes([0xEA, 0x00, 0x00, 0x00, 0xF0])
    bios = bytes(
        [
            0xBC, 0x00, 0x7C,       # MOV SP, 0x7C00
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
    memory[0xF0000:0xF0000 + len(bios)] = bios
    # BIOS vectors point to tiny INT/IRET stubs; the Python supervisor handles them.
    memory[0xF0100:0xF0103] = bytes(
        [0xCD, BIOS_DISK_VECTOR, 0xCF]  # BIOS disk hypercall; IRET
    )
    struct.pack_into("<HH", memory, 0x13 * 4, 0x0100, 0xF000)
    memory[0xF0000 + BIOS_VIDEO_HANDLER_OFFSET:
           0xF0000 + BIOS_VIDEO_HANDLER_OFFSET + 3] = bytes(
        [0xCD, BIOS_VIDEO_SERVICE_VECTOR, 0xCF]
    )
    struct.pack_into(
        "<HH", memory, 0x10 * 4, BIOS_VIDEO_HANDLER_OFFSET, 0xF000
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
    second_stage = bytearray(512)
    real_mode_code = bytes(
        [
            0xB8, 0x00, 0x00,                   # MOV AX, 0
            0x8E, 0xC0,                         # MOV ES, AX
            0xBB, 0x00, 0x80,                   # MOV BX, 0x8000
            0xB8, 0x01, 0x02,                   # MOV AX, 0x0201
            0xB9, 0x02, 0x00,                   # MOV CX, 0x0002 (CHS 0/0/2)
            0xBA, 0x80, 0x00,                   # MOV DX, 0x0080 (hard disk 0)
            0xCD, 0x13,                         # Read kernel sector from Git-backed disk
            0x72, 0x13,                         # JC error
            0x0F, 0x01, 0x16, 0x80, 0x7E,       # LGDT [0x7E80]
            0xB8, 0x11, 0x00,                   # MOV AX, 0x11
            0x0F, 0x22, 0xC0,                   # MOV CR0, AX
            0x66, 0xEA, 0x00, 0x80, 0, 0, 0x08, 0,  # JMP 0008:00008000
            0xF4,                               # error: HLT
        ]
    )
    kernel_code = bytes(
        [
            0xB8, 0x10, 0x00, 0x00, 0x00,       # MOV EAX, data selector
            0x8E, 0xD8,                         # MOV DS, AX
            0x8E, 0xD0,                         # MOV SS, AX
            0xB8, 0x0D, 0xF0, 0xDE, 0xC0,       # MOV EAX, 0xC0DEF00D
            0xA3, 0x00, 0x03, 0x00, 0x00,       # MOV [0x300], EAX
            0xF4,                               # HLT
        ]
    )
    second_stage[:len(real_mode_code)] = real_mode_code
    second_stage[0x80:0x85] = bytes([0x17, 0x00, 0x90, 0x7E, 0x00])
    _write_x86_descriptor(second_stage, 0x98, 0, 0xFFFFF, 0x9A, 0xC0)
    _write_x86_descriptor(second_stage, 0xA0, 0, 0xFFFFF, 0x92, 0xC0)

    disk = bytearray(FLOPPY_IMAGE_SIZE)
    disk[:512] = boot_sector
    disk[512:1024] = second_stage
    kernel_sector = bytearray(DISK_SECTOR_SIZE)
    kernel_sector[:len(kernel_code)] = kernel_code
    return cpu_state, bytes(memory), bytes(disk), bytes(kernel_sector)


def initialize_boot_demo(motherboard: GitMotherboard) -> str:
    cpu_state, memory, floppy, kernel_sector = create_boot_demo_machine()
    hdd = GitSparseDevice(motherboard, DISK_DEVICE, DISK_CAPACITY_BYTES)
    hdd.write(HDD_KERNEL_OFFSET, kernel_sector)
    commit = hdd.commit(
        "[PC BIOS] INITIALIZE Git-backed floppy and hard-disk boot demo",
        {
            CPU_CHIP: cpu_state,
            RAM_CHIP: memory,
            FLOPPY_CHIP: floppy,
        },
    )
    if commit is None:
        raise RuntimeError("PC boot demo initialization produced no Git changes")
    return commit


def import_boot_floppy(motherboard: GitMotherboard, image_path: Path) -> str:
    image = image_path.read_bytes()
    if len(image) != FLOPPY_IMAGE_SIZE:
        raise ValueError(
            f"Boot floppy image must be exactly {FLOPPY_IMAGE_SIZE} bytes; "
            f"got {len(image)}"
        )
    if image[510:512] != b"\x55\xAA":
        raise ValueError("Boot floppy image is missing the 0x55AA boot signature")

    return motherboard.commit_chips(
        {FLOPPY_CHIP: image},
        "[PC BIOS] IMPORT bootable 1.44 MiB floppy image",
    )


def _write_x86_descriptor(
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
    """Compile the C instruction engine into a temporary executable."""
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


def _service_hdd_read(
    cpu_state: bytes,
    memory: bytearray,
    disk: GitSparseDevice,
) -> tuple[bytes, str]:
    """Service INT 13h after the guest raises a disk-request status."""
    registers, cycles, status = decode_cpu_state(cpu_state)
    if status != STATUS_DISK_REQUEST:
        raise ValueError("CPU state does not contain a pending hard-disk read")

    ax, cx, dx, bx = registers[:4]
    es = registers[11]
    function = ax >> 8
    count = ax & 0xFF
    # BIOS INT 13h uses CHS: cylinder/head/sector are packed across CX and DX.
    sector = cx & 0x3F
    head = (dx >> 8) & 0xFF
    drive = dx & 0xFF
    cylinder = (cx >> 8) | ((cx & 0xC0) << 2)
    error = 0
    lba = 0
    destination = ((es << 4) + bx) & 0xFFFFF

    if function != 0x02 or drive != 0x80 or count == 0 or count > 127:
        error = 0x01
    elif (
        cylinder >= 1024
        or head >= HDD_HEAD_COUNT
        or sector == 0
        or sector > HDD_SECTORS_PER_TRACK
        or count > HDD_SECTORS_PER_TRACK - sector + 1
    ):
        error = 0x04
    else:
        lba = (
            (cylinder * HDD_HEAD_COUNT + head) * HDD_SECTORS_PER_TRACK
            + sector
            - 1
        )
        byte_count = count * DISK_SECTOR_SIZE
        if lba + count > DISK_CAPACITY_BYTES // DISK_SECTOR_SIZE:
            error = 0x04
        elif bx + byte_count > 0x10000 or destination + byte_count > RAM_IMAGE_SIZE:
            error = 0x09
        else:
            data = disk.read(lba * DISK_SECTOR_SIZE, byte_count)
            memory[destination:destination + byte_count] = data

    updated_registers = list(registers)
    updated_registers[0] = (error << 8) if error else count
    # The interrupt frame stores FLAGS after the saved IP and CS words.
    return_flags_offset = (registers[4] + 4) & 0xFFFF
    return_flags_address = ((registers[10] << 4) + return_flags_offset) & 0xFFFFF
    return_flags = struct.unpack_from("<H", memory, return_flags_address)[0]
    if error:
        updated_registers[13] |= 0x0001
        return_flags |= 0x0001
        trace = f"Git-backed BIOS INT 13h hard disk read failed (AH=0x{error:02X})"
    else:
        updated_registers[13] &= 0xFFFE
        return_flags &= 0xFFFE
        trace = (
            f"Git-backed BIOS INT 13h read {count} sector(s) from HDD "
            f"CHS {cylinder}/{head}/{sector} (LBA {lba})"
        )
    struct.pack_into("<H", memory, return_flags_address, return_flags)

    cr0, gdtr_base, gdtr_limit, handoff_eip = decode_cpu_extension(cpu_state)
    updated_cpu = encode_cpu_state(
        tuple(updated_registers),
        cycles,
        status=STATUS_RUNNING,
        cr0=cr0,
        gdtr_base=gdtr_base,
        gdtr_limit=gdtr_limit,
        handoff_eip=handoff_eip,
    )
    return updated_cpu, trace


def run_batch(
    motherboard: GitMotherboard,
    runner_path: Path,
    step_limit: int,
    trace: bool = False,
) -> tuple[str, str, int, int]:
    """Run on temporary chip images, service BIOS requests, then snapshot to Git."""
    if step_limit < 1:
        raise ValueError("step_limit must be at least one")

    # Read a consistent starting snapshot, run locally, and push the resulting state.
    cpu_state = upgrade_cpu_state(bytes(motherboard.read_chip(CPU_CHIP)))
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

        outputs = []
        executed_total = 0
        hdd = None
        # Disk requests pause emulation so the host can supply sectors before resuming.
        while executed_total < step_limit:
            remaining = step_limit - executed_total
            command = [
                str(runner_path),
                str(cpu_path),
                str(ram_path),
                str(disk_path),
                str(remaining),
            ]
            if trace:
                command.append("--trace")
            try:
                result = subprocess.run(command, capture_output=True, text=True, check=True)
            except subprocess.CalledProcessError as exc:
                raise RuntimeError(f"x86 runner failed:\n{exc.stderr}") from exc
            outputs.append(result.stdout)

            match = re.search(r"executed=(\d+)", result.stdout)
            if match is None:
                raise RuntimeError("x86 runner did not report its executed instruction count")
            executed = int(match.group(1))
            if executed > remaining:
                raise RuntimeError("x86 runner exceeded its instruction limit")
            executed_total += executed

            updated_cpu = cpu_path.read_bytes()
            registers, cycles, status = decode_cpu_state(updated_cpu)
            if status != STATUS_DISK_REQUEST:
                break
            if executed == 0:
                raise RuntimeError("x86 runner requested disk I/O without executing an instruction")
            if hdd is None:
                hdd = GitSparseDevice(motherboard, DISK_DEVICE, DISK_CAPACITY_BYTES)
            updated_memory = bytearray(ram_path.read_bytes())
            updated_cpu, disk_trace = _service_hdd_read(updated_cpu, updated_memory, hdd)
            cpu_path.write_bytes(updated_cpu)
            ram_path.write_bytes(updated_memory)
            outputs.append(disk_trace + "\n")
            if executed_total >= step_limit:
                break

        updated_cpu = cpu_path.read_bytes()
        updated_memory = ram_path.read_bytes()

    _, cycles, status = decode_cpu_state(updated_cpu)
    message = (
        f"[PC  #{cycles:08d}] EXECUTE up to {step_limit} instructions "
        f"status=0x{status:02X} -> {CPU_CHIP}, {RAM_CHIP}"
    )
    if status == STATUS_HANDOFF:
        ia32_cpu_state = _create_ia32_handoff_state(updated_cpu, updated_memory)
        guest_ram = GitSparseDevice(motherboard, "ram", RAM_CAPACITY_BYTES)
        guest_image = guest_ram.read_image()
        guest_image[:RAM_IMAGE_SIZE] = updated_memory
        guest_ram.update_from_image(guest_image)
        del guest_image
        commit = guest_ram.commit(
            f"{message}; handoff to protected-mode {IA32_CPU_CHIP}",
            {
                CPU_CHIP: updated_cpu,
                RAM_CHIP: updated_memory,
                IA32_CPU_CHIP: ia32_cpu_state,
            },
        )
        if commit is None:
            raise RuntimeError("Protected-mode handoff produced no Git changes")
    else:
        commit = motherboard.commit_chips(
            {CPU_CHIP: updated_cpu, RAM_CHIP: updated_memory},
            message,
        )
    return "".join(outputs), commit, cycles, status


def main() -> None:
    parser = argparse.ArgumentParser(description="Run the experimental x86 core on the Git bus.")
    parser.add_argument("--repo", default=".", help="Git checkout containing the bus remote")
    parser.add_argument("--branch", default="hw-bus", help="Git bus branch")
    parser.add_argument("--init-demo", action="store_true", help="Initialize the reset-vector demo")
    parser.add_argument(
        "--init-boot-demo",
        action="store_true",
        help="Initialize a floppy bootloader and Git-backed hard-disk kernel",
    )
    parser.add_argument(
        "--import-floppy",
        type=Path,
        help="Import a bootable 1.44 MiB floppy image into pc-floppy.img",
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
    if args.import_floppy and (args.init_demo or args.init_boot_demo):
        parser.error("--import-floppy must be run separately from initialization")
    if args.steps == 0 and not (
        args.init_demo or args.init_boot_demo or args.import_floppy
    ):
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
        print(
            f"Writing PC boot images to origin/{args.branch} "
            "(CPU, RAM, floppy, sparse HDD kernel sector)...",
            flush=True,
        )
        commit = initialize_boot_demo(motherboard)
        print(f"Initialized x86 boot demo on origin/{args.branch} [{commit[:7]}]")
    if args.import_floppy:
        commit = import_boot_floppy(motherboard, args.import_floppy)
        print(f"Imported boot floppy to origin/{args.branch} [{commit[:7]}]")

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
                if status == STATUS_HANDOFF:
                    print("Real-mode CPU handed off to the protected-mode IA-32 core.")
                else:
                    state_name = "halted" if status == STATUS_HALTED else "faulted"
                    print(f"PC execution {state_name}.")
                break


if __name__ == "__main__":
    main()
