"""Exercise IA-32 state, sparse RAM/disk, kernel boot, and batch persistence."""

import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from pc.hardware_profile import RAM_CAPACITY_BYTES
from pc.run_ia32 import (
    CPU_CHIP,
    CPU_STATE_SIZE,
    FIBONACCI_RESULT_ADDRESS,
    FIBONACCI_STEP_COUNT,
    KERNEL_DISK_OFFSET,
    KERNEL_ENTRY_OFFSET,
    KERNEL_IMAGE_SIZE,
    KERNEL_LOAD_ADDRESS,
    KERNEL_RESULT_ADDRESS,
    KERNEL_RESULT_VALUE,
    STATUS_HALTED,
    build_runner,
    boot_git_kernel_demo,
    create_git_kernel_demo_image,
    decode_cpu_state,
    encode_cpu_state,
    initialize_demo,
    initialize_git_kernel_demo,
    initialize_protected_fibonacci,
    initialize_raw_binary,
    run_batch,
    upgrade_cpu_state,
)
from tools.bus import GitMotherboard


class Ia32GitBusIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.runner_dir = tempfile.TemporaryDirectory(prefix="git-ram-ia32-test-")
        suffix = ".exe" if os.name == "nt" else ""
        cls.runner_path = Path(cls.runner_dir.name) / f"ia32-runner{suffix}"
        build_runner(cls.runner_path)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.runner_dir.cleanup()

    def make_motherboard(self, root: Path) -> GitMotherboard:
        remote = root / "remote.git"
        checkout = root / "checkout"
        subprocess.run(["git", "init", "--bare", str(remote)], check=True, capture_output=True)
        subprocess.run(["git", "init", str(checkout)], check=True, capture_output=True)
        for key, value in (
            ("user.name", "Integration Test"),
            ("user.email", "integration@example.invalid"),
        ):
            subprocess.run(
                ["git", "config", key, value],
                cwd=checkout,
                check=True,
                capture_output=True,
            )
        subprocess.run(
            ["git", "remote", "add", "origin", str(remote)],
            cwd=checkout,
            check=True,
            capture_output=True,
        )
        subprocess.run(
            ["git", "commit", "--allow-empty", "-m", "Initialize test bus"],
            cwd=checkout,
            check=True,
            capture_output=True,
        )
        subprocess.run(
            ["git", "push", "origin", "HEAD:refs/heads/hw-bus"],
            cwd=checkout,
            check=True,
            capture_output=True,
        )
        return GitMotherboard(repo_dir=str(checkout), branch="hw-bus")

    def test_upgrades_legacy_cpu_state(self) -> None:
        legacy = encode_cpu_state((1, 2, 3, 4, 5, 6, 7, 8), eip=9)[:56]
        upgraded = upgrade_cpu_state(legacy)

        self.assertEqual(len(upgraded), CPU_STATE_SIZE)
        registers, eip, _, cycles, status = decode_cpu_state(upgraded)
        self.assertEqual(registers, (1, 2, 3, 4, 5, 6, 7, 8))
        self.assertEqual((eip, cycles, status), (9, 0, 0))

    def test_executes_and_atomically_commits_cpu_and_ram(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-ia32-bus-test-") as temp_dir:
            root = Path(temp_dir)
            motherboard = self.make_motherboard(root)
            initialize_demo(motherboard)

            output, commit_sha, cycles, status = run_batch(
                motherboard,
                self.runner_path,
                step_limit=6,
                trace=True,
            )

            self.assertIn("x86 opcode 0x89 ModR/M", output)
            self.assertEqual((cycles, status), (6, STATUS_HALTED))

            committed_cpu = motherboard.git("show", f"{commit_sha}:{CPU_CHIP}")
            registers, _, _, committed_cycles, committed_status = decode_cpu_state(committed_cpu)
            self.assertEqual(registers[0], 0x12345678)
            self.assertEqual((committed_cycles, committed_status), (6, STATUS_HALTED))

            committed_page = motherboard.git(
                "show",
                f"{commit_sha}:pc/ram/page-{1:016x}.bin",
            )
            self.assertEqual(committed_page[:4], b"\x78\x56\x34\x12")
            self.assertEqual(len(committed_page), 4096)
            self.assertEqual(RAM_CAPACITY_BYTES, 128 * 1024**2)

    def test_runs_protected_mode_fibonacci_and_commits_results(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-ia32-fibonacci-test-") as temp_dir:
            root = Path(temp_dir)
            motherboard = self.make_motherboard(root)
            initialize_protected_fibonacci(motherboard)

            output, commit_sha, cycles, status = run_batch(
                motherboard,
                self.runner_path,
                step_limit=FIBONACCI_STEP_COUNT,
                trace=True,
            )

            self.assertIn("LGDT", output)
            self.assertIn("JMP far", output)
            self.assertEqual((cycles, status), (FIBONACCI_STEP_COUNT, STATUS_HALTED))

            committed_cpu = motherboard.git("show", f"{commit_sha}:{CPU_CHIP}")
            self.assertEqual(struct.unpack_from("<I", committed_cpu, 56)[0] & 1, 1)
            self.assertEqual(struct.unpack_from("<H", committed_cpu, 66)[0], 0x08)
            self.assertEqual(struct.unpack_from("<H", committed_cpu, 78)[0], 0x10)
            self.assertEqual(struct.unpack_from("<H", committed_cpu, 102)[0], 0x10)

            committed_page = motherboard.git(
                "show",
                f"{commit_sha}:pc/ram/page-{0:016x}.bin",
            )
            fibonacci = struct.unpack_from(
                "<10I",
                committed_page,
                FIBONACCI_RESULT_ADDRESS,
            )
            self.assertEqual(fibonacci, (0, 1, 1, 2, 3, 5, 8, 13, 21, 34))

    def test_boots_protected_kernel_from_git_backed_disk(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-ia32-kernel-test-") as temp_dir:
            motherboard = self.make_motherboard(Path(temp_dir))
            image = create_git_kernel_demo_image()
            self.assertEqual(len(image), KERNEL_IMAGE_SIZE)

            disk_commit = initialize_git_kernel_demo(motherboard)
            disk_page_path = "pc/disk/page-0000000000000000.bin"
            committed_disk = motherboard.git("show", f"{disk_commit}:{disk_page_path}")
            self.assertEqual(
                committed_disk[KERNEL_DISK_OFFSET : KERNEL_DISK_OFFSET + KERNEL_IMAGE_SIZE],
                image,
            )

            boot_git_kernel_demo(motherboard)
            staged_cpu = bytes(motherboard.read_chip(CPU_CHIP, fetch_first=False))
            staged_registers, staged_eip, _, _, _ = decode_cpu_state(staged_cpu)
            self.assertEqual(staged_eip, KERNEL_LOAD_ADDRESS + KERNEL_ENTRY_OFFSET)
            self.assertEqual(staged_registers, (0,) * 8)

            output, commit_sha, cycles, status = run_batch(
                motherboard,
                self.runner_path,
                step_limit=10,
                trace=True,
            )
            self.assertIn("LGDT", output)
            self.assertIn("JMP far", output)
            self.assertEqual((cycles, status), (10, STATUS_HALTED))

            committed_cpu = motherboard.git("show", f"{commit_sha}:{CPU_CHIP}")
            self.assertEqual(decode_cpu_state(committed_cpu)[0][0], KERNEL_RESULT_VALUE)
            result_page = motherboard.git("show", f"{commit_sha}:pc/ram/page-{0:016x}.bin")
            self.assertEqual(
                struct.unpack_from("<I", result_page, KERNEL_RESULT_ADDRESS)[0],
                KERNEL_RESULT_VALUE,
            )
            loaded_kernel_page = motherboard.git(
                "show",
                f"{commit_sha}:pc/ram/page-{KERNEL_LOAD_ADDRESS // 4096:016x}.bin",
            )
            self.assertEqual(loaded_kernel_page[:KERNEL_IMAGE_SIZE], image)
            self.assertEqual(motherboard.git("show", f"{commit_sha}:{disk_page_path}"), committed_disk)

    def test_loads_raw_flat_binary_and_commits_execution(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-ia32-raw-test-") as temp_dir:
            root = Path(temp_dir)
            motherboard = self.make_motherboard(root)
            for invalid_program, load_address, entry_address in (
                (b"", 0x1000, 0x1000),
                (b"MZ\x00\x00", 0x1000, 0x1000),
                (b"\x90", RAM_CAPACITY_BYTES, RAM_CAPACITY_BYTES),
                (b"\x90", 0x1000, 0x1001),
            ):
                with self.subTest(load_address=load_address, entry_address=entry_address):
                    with self.assertRaises(ValueError):
                        initialize_raw_binary(
                            motherboard,
                            invalid_program,
                            load_address,
                            entry_address,
                        )

            program = bytes(
                [
                    0xB8, 0x2A, 0x00, 0x00, 0x00,       # MOV EAX, 42
                    0xA3, 0x00, 0x03, 0x00, 0x00,       # MOV [0x300], EAX
                    0xF4,                               # HLT
                ]
            )
            initialize_raw_binary(motherboard, program, 0x1000, 0x1000)

            output, commit_sha, cycles, status = run_batch(
                motherboard,
                self.runner_path,
                step_limit=3,
                trace=True,
            )

            self.assertIn("MOV r0, 0x0000002A", output)
            self.assertEqual((cycles, status), (3, STATUS_HALTED))
            committed_cpu = motherboard.git("show", f"{commit_sha}:{CPU_CHIP}")
            self.assertEqual(decode_cpu_state(committed_cpu)[1], 0x100B)

            committed_page = motherboard.git(
                "show",
                f"{commit_sha}:pc/ram/page-{0:016x}.bin",
            )
            self.assertEqual(committed_page[0x300:0x304], b"\x2A\x00\x00\x00")


if __name__ == "__main__":
    unittest.main()
