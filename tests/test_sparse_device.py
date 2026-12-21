"""Verify sparse Git pages, zero-filled reads, diffs, and capacity checks."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from pc.sparse_device import (
    DISK_CAPACITY_BYTES,
    PAGE_SIZE,
    RAM_CAPACITY_BYTES,
    GitSparseDevice,
)
from pc.hardware_profile import (
    CPU_TARGET,
    DIRECTX_TARGET,
    GPU_MEMORY_BYTES,
    GPU_TARGET,
    PROFILE_NAME,
    SUPPORTED_OS_TARGET,
)
from tools.bus import GitMotherboard


class GitSparseDeviceTests(unittest.TestCase):
    def test_profile_matches_original_halo_pc_minimums(self) -> None:
        self.assertIn("Pentium II", CPU_TARGET)
        self.assertEqual(RAM_CAPACITY_BYTES, 128 * 1024**2)
        self.assertIn("T&L", GPU_TARGET)
        self.assertEqual(GPU_MEMORY_BYTES, 32 * 1024**2)
        self.assertEqual(DIRECTX_TARGET, "DirectX 8.1")
        self.assertEqual(DISK_CAPACITY_BYTES, 1_200_000_000)
        self.assertIn("Windows XP", SUPPORTED_OS_TARGET)
        self.assertIn("Halo: Combat Evolved", PROFILE_NAME)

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

    def test_large_ram_and_disk_are_logical_sparse_capacities(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-sparse-test-") as temp_dir:
            motherboard = self.make_motherboard(Path(temp_dir))
            ram = GitSparseDevice(motherboard, "ram", RAM_CAPACITY_BYTES)
            disk = GitSparseDevice(motherboard, "disk", DISK_CAPACITY_BYTES)

            self.assertEqual(ram.read(RAM_CAPACITY_BYTES - 1, 1), b"\x00")
            self.assertEqual(disk.read(DISK_CAPACITY_BYTES - 1, 1), b"\x00")
            self.assertIsNone(ram.commit("[TEST] empty sparse read"))
            allocated_pages = subprocess.run(
                ["git", "ls-tree", "-r", "--name-only", "origin/hw-bus", "pc"],
                cwd=Path(temp_dir) / "checkout",
                check=True,
                capture_output=True,
                text=True,
            ).stdout.splitlines()
            self.assertEqual(allocated_pages, [])

    def test_cross_page_writes_commit_and_reload_from_git(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-sparse-test-") as temp_dir:
            root = Path(temp_dir)
            motherboard = self.make_motherboard(root)
            ram = GitSparseDevice(motherboard, "ram", RAM_CAPACITY_BYTES)
            offset = PAGE_SIZE - 2
            payload = b"\x11\x22\x33\x44\x55"

            ram.write(offset, payload)
            commit_sha = ram.commit("[TEST] write across sparse pages")

            self.assertIsNotNone(commit_sha)
            self.assertEqual(ram.commit("[TEST] no pending writes"), None)
            reloaded = GitSparseDevice(motherboard, "ram", RAM_CAPACITY_BYTES)
            self.assertEqual(reloaded.read(offset, len(payload)), payload)
            self.assertEqual(reloaded.read(0, 1), b"\x00")

            page_paths = subprocess.run(
                ["git", "ls-tree", "-r", "--name-only", "origin/hw-bus", "pc/ram"],
                cwd=root / "checkout",
                check=True,
                capture_output=True,
                text=True,
            ).stdout.splitlines()
            self.assertEqual(len(page_paths), 2)

    def test_reads_and_commits_full_sparse_image(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-sparse-test-") as temp_dir:
            root = Path(temp_dir)
            motherboard = self.make_motherboard(root)
            capacity = PAGE_SIZE * 3
            device = GitSparseDevice(motherboard, "ram", capacity)
            image = bytearray(capacity)
            image[PAGE_SIZE + 10 : PAGE_SIZE + 14] = b"\x10\x20\x30\x40"

            device.update_from_image(image)
            commit_sha = device.commit("[TEST] commit sparse image page")

            self.assertIsNotNone(commit_sha)
            reloaded = GitSparseDevice(motherboard, "ram", capacity)
            self.assertEqual(reloaded.read_image(), image)

    def test_rejects_access_outside_capacity(self) -> None:
        with tempfile.TemporaryDirectory(prefix="git-ram-sparse-test-") as temp_dir:
            motherboard = self.make_motherboard(Path(temp_dir))
            ram = GitSparseDevice(motherboard, "ram", RAM_CAPACITY_BYTES)

            with self.assertRaises(IndexError):
                ram.read(RAM_CAPACITY_BYTES, 1)
            with self.assertRaises(IndexError):
                ram.write(RAM_CAPACITY_BYTES - 1, b"\x00\x01")


if __name__ == "__main__":
    unittest.main()
