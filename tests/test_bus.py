"""Exercise GitMotherboard commits, preservation, and concurrent-push handling."""

import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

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

            writer = root / "writer"
            subprocess.run(
                ["git", "clone", "--branch", "hw-bus", str(remote), str(writer)],
                check=True,
                capture_output=True,
            )
            for key, value in (
                ("user.name", "Concurrent Writer"),
                ("user.email", "writer@example.invalid"),
            ):
                subprocess.run(
                    ["git", "config", key, value],
                    cwd=writer,
                    check=True,
                    capture_output=True,
                )

            motherboard = GitMotherboard(repo_dir=str(checkout), branch="hw-bus")
            original_git = motherboard.git
            concurrent_push_done = False

            def push_with_concurrent_update(
                *args: str,
                input_bytes: bytes | None = None,
                env: dict[str, str] | None = None,
            ) -> bytes:
                nonlocal concurrent_push_done
                if args and args[0] == "push" and not concurrent_push_done:
                    (writer / "other-chip.bin").write_bytes(b"concurrent state")
                    subprocess.run(
                        ["git", "add", "other-chip.bin"],
                        cwd=writer,
                        check=True,
                        capture_output=True,
                    )
                    subprocess.run(
                        ["git", "commit", "-m", "Concurrent chip update"],
                        cwd=writer,
                        check=True,
                        capture_output=True,
                    )
                    subprocess.run(
                        ["git", "push", "origin", "HEAD:refs/heads/hw-bus"],
                        cwd=writer,
                        check=True,
                        capture_output=True,
                    )
                    concurrent_push_done = True
                return original_git(*args, input_bytes=input_bytes, env=env)

            with patch.object(motherboard, "git", side_effect=push_with_concurrent_update):
                with patch("tools.bus.time.sleep"):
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
            self.assertIn("other-chip.bin", committed_files)
            for path, expected in (
                ("other-chip.bin", b"concurrent state"),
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
