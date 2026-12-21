"""Integration tests for the real-mode PC, BIOS services, and protected-mode handoff."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from pc.run import (
    CPU_CHIP,
    FLOPPY_CHIP,
    FLOPPY_IMAGE_SIZE,
    BIOS_VIDEO_HANDLER_OFFSET,
    BIOS_VIDEO_SERVICE_VECTOR,
    RAM_CHIP,
    STATUS_HALTED,
    build_runner,
    create_boot_demo_machine,
    create_demo_machine,
    decode_cpu_extension,
    decode_cpu_state,
    run_batch,
    initialize_boot_demo,
    import_boot_floppy,
)
from pc.run_ia32 import (
    CPU_CHIP as IA32_CPU_CHIP,
    STATUS_HALTED as IA32_STATUS_HALTED,
    build_runner as build_ia32_runner,
    decode_cpu_state as decode_ia32_cpu_state,
    run_batch as run_ia32_batch,
)
from tools.bus import GitMotherboard


class GitBusX86IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.runner_dir = tempfile.TemporaryDirectory(prefix="git-ram-pc-test-")
        suffix = ".exe" if os.name == "nt" else ""
        cls.runner_path = Path(cls.runner_dir.name) / f"x86-runner{suffix}"
        cls.ia32_runner_path = Path(cls.runner_dir.name) / f"ia32-runner{suffix}"
        build_runner(cls.runner_path)
        build_ia32_runner(cls.ia32_runner_path)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.runner_dir.cleanup()

    def test_boot_demo_installs_bios_teletype_handler(self) -> None:
        _, memory, _, _ = create_boot_demo_machine()

        self.assertEqual(memory[0x40:0x44], bytes([0x20, 0x01, 0x00, 0xF0]))
        handler = 0xF0000 + BIOS_VIDEO_HANDLER_OFFSET
        self.assertEqual(
            memory[handler:handler + 3],
            bytes([0xCD, BIOS_VIDEO_SERVICE_VECTOR, 0xCF]),
        )

    def make_motherboard(self, root: Path) -> tuple[GitMotherboard, Path]:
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
        return GitMotherboard(repo_dir=str(checkout), branch="hw-bus"), remote

    def test_runs_and_persists_reset_vector_program_in_local_git_bus(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-pc-bus-test-") as temp_dir:
            motherboard, remote = self.make_motherboard(Path(temp_dir))
            cpu_state, memory = create_demo_machine()
            motherboard.commit_chips(
                {
                    CPU_CHIP: cpu_state,
                    RAM_CHIP: memory,
                    FLOPPY_CHIP: bytes(FLOPPY_IMAGE_SIZE),
                },
                "[TEST] Initialize x86 demo",
            )

            first_trace, _, first_cycles, first_status = run_batch(
                motherboard, self.runner_path, step_limit=2, trace=True
            )
            self.assertIn("JMP far 0000:7C00", first_trace)
            self.assertEqual((first_cycles, first_status), (2, 0))

            second_trace, _, cycles, status = run_batch(
                motherboard, self.runner_path, step_limit=2, trace=True
            )
            self.assertIn("ADD AX, 0x0001", second_trace)
            self.assertEqual(cycles, 4)
            self.assertEqual(status, STATUS_HALTED)

            persisted_cpu = bytes(motherboard.read_chip(CPU_CHIP))
            persisted_ram = bytes(motherboard.read_chip(RAM_CHIP, fetch_first=False))
            registers, persisted_cycles, persisted_status = decode_cpu_state(persisted_cpu)
            self.assertEqual(registers[0], 0x1235)
            self.assertEqual((persisted_cycles, persisted_status), (4, STATUS_HALTED))
            self.assertEqual(len(persisted_ram), 1 << 20)
            self.assertEqual(
                subprocess.run(
                    ["git", "--git-dir", str(remote), "show", "hw-bus:pc-cpu.bin"],
                    check=True,
                    capture_output=True,
                ).stdout,
                persisted_cpu,
            )

    def test_imports_bootable_floppy_image_to_git_bus(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-pc-floppy-import-") as temp_dir:
            root = Path(temp_dir)
            motherboard, remote = self.make_motherboard(root)
            image = bytearray(FLOPPY_IMAGE_SIZE)
            image[:3] = b"\xEB\x3C\x90"
            image[510:512] = b"\x55\xAA"
            image_path = root / "freedos.img"
            image_path.write_bytes(image)

            commit = import_boot_floppy(motherboard, image_path)

            self.assertEqual(
                motherboard.git("show", f"{commit}:{FLOPPY_CHIP}"),
                bytes(image),
            )
            self.assertEqual(
                motherboard.git(
                    "--git-dir",
                    str(remote),
                    "show",
                    f"hw-bus:{FLOPPY_CHIP}",
                ),
                bytes(image),
            )

    def test_rejects_invalid_boot_floppy_images(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-pc-floppy-import-") as temp_dir:
            root = Path(temp_dir)
            motherboard, _ = self.make_motherboard(root)
            image_path = root / "invalid.img"

            image_path.write_bytes(b"too small")
            with self.assertRaisesRegex(ValueError, "must be exactly"):
                import_boot_floppy(motherboard, image_path)

            image_path.write_bytes(bytes(FLOPPY_IMAGE_SIZE))
            with self.assertRaisesRegex(ValueError, "boot signature"):
                import_boot_floppy(motherboard, image_path)

    def test_guest_loads_kernel_from_git_hard_disk_after_floppy_boot(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-pc-boot-test-") as temp_dir:
            motherboard, _ = self.make_motherboard(Path(temp_dir))
            cpu_state, memory, floppy, kernel_sector = create_boot_demo_machine()
            init_commit = initialize_boot_demo(motherboard)
            kernel_disk_page = motherboard.git(
                "show",
                f"{init_commit}:pc/disk/page-{0:016x}.bin",
            )
            self.assertEqual(kernel_disk_page[512:1024], kernel_sector)

            handoff_trace, commit_sha, cycles, status = run_batch(
                motherboard, self.runner_path, step_limit=100, trace=True
            )
            self.assertIn("BIOS INT 13h read 1 sector(s) from CHS 0/0/1", handoff_trace)
            self.assertIn("BIOS INT 13h read 1 sector(s) from CHS 0/0/2", handoff_trace)
            self.assertIn("BIOS INT 13h hard disk read pending from CHS 0/0/2", handoff_trace)
            self.assertIn("Git-backed BIOS INT 13h read 1 sector(s) from HDD", handoff_trace)
            self.assertIn("LGDT", handoff_trace)
            self.assertIn("MOV CR0, AX", handoff_trace)
            self.assertIn("PROTECTED-MODE HANDOFF", handoff_trace)
            self.assertEqual((cycles, status), (38, 2))

            persisted_cpu = bytes(motherboard.read_chip(CPU_CHIP))
            registers, persisted_cycles, persisted_status = decode_cpu_state(persisted_cpu)
            self.assertEqual((persisted_cycles, persisted_status), (38, 2))
            self.assertEqual(decode_cpu_extension(persisted_cpu)[0], 0x11)
            pc_memory = motherboard.read_chip(RAM_CHIP, fetch_first=False)
            self.assertEqual(pc_memory[0x7C00:0x7E00], floppy[:512])
            self.assertEqual(pc_memory[0x7E00:0x8000], floppy[512:1024])
            self.assertEqual(pc_memory[0x8000:0x8200], kernel_sector)

            ia32_cpu = bytes(motherboard.read_chip(IA32_CPU_CHIP, fetch_first=False))
            ia32_registers, ia32_eip, _, ia32_cycles, ia32_status = decode_ia32_cpu_state(
                ia32_cpu
            )
            self.assertEqual((ia32_eip, ia32_cycles, ia32_status), (0x8000, 38, 0))
            self.assertEqual(ia32_registers[0], 0x11)

            protected_trace, commit_sha, cycles, status = run_ia32_batch(
                motherboard,
                self.ia32_runner_path,
                step_limit=6,
                trace=True,
            )
            self.assertIn("MOV segment[1]", protected_trace)
            self.assertEqual((cycles, status), (44, IA32_STATUS_HALTED))
            persisted_ia32 = bytes(motherboard.read_chip(IA32_CPU_CHIP))
            self.assertEqual(decode_ia32_cpu_state(persisted_ia32)[0][0], 0xC0DEF00D)
            guest_ram_page = motherboard.git(
                "show",
                f"{commit_sha}:pc/ram/page-{0:016x}.bin",
            )
            self.assertEqual(guest_ram_page[0x300:0x304], b"\x0D\xF0\xDE\xC0")
            self.assertEqual(
                motherboard.git("show", f"{commit_sha}:pc-floppy.img"),
                floppy,
            )


if __name__ == "__main__":
    unittest.main()
