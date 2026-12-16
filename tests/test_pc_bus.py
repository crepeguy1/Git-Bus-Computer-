import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from pc.run import (
    CPU_CHIP,
    RAM_CHIP,
    STATUS_HALTED,
    build_runner,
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

    def test_runs_and_persists_reset_vector_program_in_local_git_bus(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-pc-bus-test-") as temp_dir:
            root = Path(temp_dir)
            remote = root / "remote.git"
            checkout = root / "checkout"
            subprocess.run(
                ["git", "init", "--bare", str(remote)],
                check=True,
                capture_output=True,
            )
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

            motherboard = GitMotherboard(repo_dir=str(checkout), branch="hw-bus")
            cpu_state, memory = create_demo_machine()
            motherboard.commit_chips(
                {CPU_CHIP: cpu_state, RAM_CHIP: memory},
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


if __name__ == "__main__":
    unittest.main()
