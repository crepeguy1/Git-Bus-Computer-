import subprocess
import tempfile
import unittest
from pathlib import Path

from git_ram import GitBusRAM


class GitBusRAMBootstrapTests(unittest.TestCase):
    def test_initializes_missing_remote_branch_and_ram_image(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            remote = root / "remote.git"
            checkout = root / "checkout"
            subprocess.run(["git", "init", "--bare", str(remote)], check=True, capture_output=True)
            subprocess.run(["git", "init", str(checkout)], check=True, capture_output=True)
            subprocess.run(
                ["git", "config", "user.name", "Test User"],
                cwd=checkout,
                check=True,
                capture_output=True,
            )
            subprocess.run(
                ["git", "config", "user.email", "test@example.invalid"],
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

            ram = GitBusRAM(
                filename="ram.bin",
                size_bytes=128,
                repo_dir=str(checkout),
                branch="ram-bus",
            )
            self.assertEqual(ram.read(0, 128), bytes(128))

            ram.write(17, b"\x21\x22", label="test write")
            self.assertEqual(ram.read(17, 2), b"\x21\x22")
            self.assertEqual(
                subprocess.run(
                    ["git", "--git-dir", str(remote), "show", "ram-bus:ram.bin"],
                    check=True,
                    capture_output=True,
                ).stdout,
                bytes(128)[:17] + b"\x21\x22" + bytes(109),
            )


if __name__ == "__main__":
    unittest.main()
