import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from pc.hardware_profile import RAM_CAPACITY_BYTES
from pc.run_ia32 import (
    CPU_CHIP,
    CPU_STATE_SIZE,
    STATUS_HALTED,
    build_runner,
    decode_cpu_state,
    encode_cpu_state,
    initialize_demo,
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


if __name__ == "__main__":
    unittest.main()
