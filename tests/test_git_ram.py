"""Check bootstrap, bounds, and remote persistence for the original RAM device."""

import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from git_ram import GitBusRAM


class GitBusRAMBootstrapTests(unittest.TestCase):
    def make_repository(self, root: Path) -> tuple[Path, Path]:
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
        return remote, checkout

    def remote_ram(self, remote: Path) -> bytes:
        return subprocess.run(
            ["git", "--git-dir", str(remote), "show", "ram-bus:ram.bin"],
            check=True,
            capture_output=True,
        ).stdout

    def test_initializes_missing_remote_branch_and_ram_image(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            remote, checkout = self.make_repository(Path(temp_dir))
            ram = GitBusRAM(
                filename="ram.bin",
                size_bytes=128,
                repo_dir=str(checkout),
                branch="ram-bus",
            )
            self.assertEqual(ram.read(0, 128), bytes(128))

            ram.write(17, b"\x21\x22", label="test write")
            self.assertEqual(ram.read(17, 2), b"\x21\x22")
            self.assertEqual(self.remote_ram(remote), bytes(128)[:17] + b"\x21\x22" + bytes(109))

    def test_fetch_failure_does_not_replace_existing_ram_image(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            remote, checkout = self.make_repository(Path(temp_dir))
            GitBusRAM(repo_dir=str(checkout), size_bytes=128).write(17, b"\xA5")
            original_image = self.remote_ram(remote)

            original_git = GitBusRAM._git
            fetch_failed = False

            def fail_first_fetch(
                instance: GitBusRAM,
                *args: str,
                input_bytes: bytes | None = None,
                env: dict[str, str] | None = None,
            ) -> bytes:
                nonlocal fetch_failed
                if args[:2] == ("fetch", "origin") and not fetch_failed:
                    fetch_failed = True
                    raise subprocess.CalledProcessError(
                        1,
                        ["git", *args],
                        stderr=b"simulated temporary fetch failure",
                    )
                return original_git(
                    instance,
                    *args,
                    input_bytes=input_bytes,
                    env=env,
                )

            with patch.object(GitBusRAM, "_git", fail_first_fetch):
                with self.assertRaises(subprocess.CalledProcessError):
                    GitBusRAM(repo_dir=str(checkout), size_bytes=128)

            self.assertEqual(self.remote_ram(remote), original_image)


if __name__ == "__main__":
    unittest.main()
