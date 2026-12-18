import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.bus import GitMotherboard


class GitMotherboardCommitTests(unittest.TestCase):
    def test_commits_multiple_chips_and_preserves_existing_files(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-bus-test-") as temp_dir:
            root = Path(temp_dir)
            remote = root / "remote.git"
            checkout = root / "checkout"
            subprocess.run(
                ["git", "init", "--bare", str(remote)],
                check=True,
                capture_output=True,
            )
            subprocess.run(
                ["git", "init", str(checkout)],
                check=True,
                capture_output=True,
            )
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
            (checkout / "existing.bin").write_bytes(b"keep this chip")
            subprocess.run(
                ["git", "add", "existing.bin"],
                cwd=checkout,
                check=True,
                capture_output=True,
            )
            subprocess.run(
                ["git", "commit", "-m", "Initialize test bus"],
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
                ["git", "push", "origin", "HEAD:refs/heads/hw-bus"],
                cwd=checkout,
                check=True,
                capture_output=True,
            )

            motherboard = GitMotherboard(repo_dir=str(checkout), branch="hw-bus")
            commit = motherboard.commit_chips(
                {
                    "pc-cpu.bin": b"cpu-state",
                    "pc/ram/page-0000000000000000.bin": b"ram-page",
                    "pc-floppy.img": b"floppy-image",
                },
                "[TEST] Commit multiple hardware images",
            )

            committed_files = subprocess.run(
                ["git", "--git-dir", str(remote), "ls-tree", "-r", "--name-only", commit],
                check=True,
                capture_output=True,
            ).stdout.decode().splitlines()
            self.assertIn("existing.bin", committed_files)
            for path, expected in (
                ("pc-cpu.bin", b"cpu-state"),
                ("pc/ram/page-0000000000000000.bin", b"ram-page"),
                ("pc-floppy.img", b"floppy-image"),
            ):
                actual = subprocess.run(
                    ["git", "--git-dir", str(remote), "show", f"{commit}:{path}"],
                    check=True,
                    capture_output=True,
                ).stdout
                self.assertEqual(actual, expected)


if __name__ == "__main__":
    unittest.main()
