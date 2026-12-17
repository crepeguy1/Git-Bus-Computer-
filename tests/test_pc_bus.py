import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from pc.run import (
    CPU_CHIP,
    FLOPPY_CHIP,
    FLOPPY_IMAGE_SIZE,
    RAM_CHIP,
    STATUS_HALTED,
    build_runner,
    create_boot_demo_machine,
    create_demo_machine,
    decode_cpu_state,
    run_batch,
)
from tools.bus import GitMotherboard


class GitBusX86IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.runner_dir = tempfile.TemporaryDirectory(prefix="git-ram-pc-test-")
        suffix = ".exe" if os.name == "nt" else ""
        cls.runner_path = Path(cls.runner_dir.name) / f"x86-runner{suffix}"
        build_runner(cls.runner_path)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.runner_dir.cleanup()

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

    def test_boot_sector_reads_second_stage_from_git_floppy(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-pc-boot-test-") as temp_dir:
            motherboard, _ = self.make_motherboard(Path(temp_dir))
            cpu_state, memory, disk = create_boot_demo_machine()
            motherboard.commit_chips(
                {
                    CPU_CHIP: cpu_state,
                    RAM_CHIP: memory,
                    FLOPPY_CHIP: disk,
                },
                "[TEST] Initialize floppy boot path",
            )

            bios_trace, _, cycles, status = run_batch(
                motherboard, self.runner_path, step_limit=8, trace=True
            )
            self.assertIn("BIOS INT 13h read 1 sector(s) from CHS 0/0/1", bios_trace)
            self.assertEqual((cycles, status), (8, 0))
            loaded_boot_sector = motherboard.read_chip(
                RAM_CHIP,
                fetch_first=False,
            )[0x7C00:0x7E00]
            self.assertEqual(loaded_boot_sector, disk[:512])

            boot_trace, _, cycles, status = run_batch(
                motherboard, self.runner_path, step_limit=11, trace=True
            )
            self.assertIn("BIOS INT 13h read 1 sector(s) from CHS 0/0/2", boot_trace)
            self.assertEqual((cycles, status), (19, 0))
            loaded_second_stage = motherboard.read_chip(
                RAM_CHIP,
                fetch_first=False,
            )[0x7E00:0x8000]
            self.assertEqual(loaded_second_stage, disk[512:1024])

            stage_trace, commit_sha, cycles, status = run_batch(
                motherboard, self.runner_path, step_limit=3, trace=True
            )
            self.assertIn("ADD AX, 0x0001", stage_trace)
            self.assertEqual((cycles, status), (22, STATUS_HALTED))

            persisted_cpu = bytes(motherboard.read_chip(CPU_CHIP))
            registers, persisted_cycles, persisted_status = decode_cpu_state(persisted_cpu)
            self.assertEqual(registers[0], 0x1235)
            self.assertEqual((persisted_cycles, persisted_status), (22, STATUS_HALTED))
            self.assertEqual(
                motherboard.git("show", f"{commit_sha}:pc-floppy.img"),
                disk,
            )


if __name__ == "__main__":
    unittest.main()
