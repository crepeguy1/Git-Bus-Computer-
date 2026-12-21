"""Run assembled 8-bit programs through the C CPU and Git-backed bus."""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.asm import assemble

ROOT = Path(__file__).resolve().parents[1]


class CpuProgramIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        compiler = os.environ.get("CC", "gcc")
        compiler_path = shutil.which(compiler)
        if compiler_path is None:
            raise unittest.SkipTest(f"C compiler not found: {compiler}")

        cls.temp_dir = tempfile.TemporaryDirectory(prefix="git-ram-cpu-test-")
        cls.runner = Path(cls.temp_dir.name) / ("cpu-runner.exe" if os.name == "nt" else "cpu-runner")
        subprocess.run(
            [
                compiler_path,
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-Werror",
                str(ROOT / "cpu" / "cpu.c"),
                str(ROOT / "tests" / "cpu_program_runner.c"),
                "-o",
                str(cls.runner),
            ],
            check=True,
            capture_output=True,
            text=True,
        )

    @classmethod
    def tearDownClass(cls) -> None:
        if hasattr(cls, "temp_dir"):
            cls.temp_dir.cleanup()

    def test_assembled_fibonacci_program_runs_on_cpu_and_stores_results(self) -> None:
        source = (ROOT / "programs" / "fibonacci.asm").read_text(encoding="utf-8")
        program = assemble(source)

        with tempfile.TemporaryDirectory(prefix="git-ram-fibonacci-") as temp_dir:
            program_path = Path(temp_dir) / "program.bin"
            ram_path = Path(temp_dir) / "ram.bin"
            cpu_path = Path(temp_dir) / "cpu.bin"
            program_path.write_bytes(program)

            result = subprocess.run(
                [str(self.runner), str(program_path), str(ram_path), str(cpu_path)],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertIn("HALTED after", result.stdout)
            self.assertEqual(list(ram_path.read_bytes()[0x0300:0x030A]), [0, 1, 1, 2, 3, 5, 8, 13, 21, 34])
            cpu = cpu_path.read_bytes()
            self.assertEqual(len(cpu), 16)
            self.assertEqual(cpu[5], 0x01)


if __name__ == "__main__":
    unittest.main()
