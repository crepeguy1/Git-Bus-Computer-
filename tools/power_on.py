"""Initialize all 8-bit demo chips and install the built-in hexadecimal font."""

import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.bus import CHIP_SIZES, GitMotherboard

# Built-in 4x5 BIOS hex font sprites (0-F), 5 bytes each -> 80 bytes at RAM 0x0000..0x004F
BIOS_FONT = bytes([
    0xF0, 0x90, 0x90, 0x90, 0xF0,  # 0
    0x20, 0x60, 0x20, 0x20, 0x70,  # 1
    0xF0, 0x10, 0xF0, 0x80, 0xF0,  # 2
    0xF0, 0x10, 0xF0, 0x10, 0xF0,  # 3
    0x90, 0x90, 0xF0, 0x10, 0x10,  # 4
    0xF0, 0x80, 0xF0, 0x10, 0xF0,  # 5
    0xF0, 0x80, 0xF0, 0x90, 0xF0,  # 6
    0xF0, 0x10, 0x20, 0x40, 0x40,  # 7
    0xF0, 0x90, 0xF0, 0x90, 0xF0,  # 8
    0xF0, 0x90, 0xF0, 0x10, 0xF0,  # 9
    0xF0, 0x90, 0xF0, 0x90, 0x90,  # A
    0xE0, 0x90, 0xE0, 0x90, 0xE0,  # B
    0xF0, 0x80, 0x80, 0x80, 0xF0,  # C
    0xE0, 0x90, 0x90, 0x90, 0xE0,  # D
    0xF0, 0x80, 0xF0, 0x80, 0xF0,  # E
    0xF0, 0x80, 0xF0, 0x80, 0x80,  # F
])


def _ensure_bus_branch(mb: GitMotherboard) -> None:
    """Create an empty root commit on origin/<branch> if the branch does not exist yet."""
    try:
        mb.fetch()
    except subprocess.CalledProcessError:
        with tempfile.NamedTemporaryFile(delete=False) as tmp_idx:
            tmp_idx_path = tmp_idx.name
        os.unlink(tmp_idx_path)

        try:
            empty_tree = mb.git("write-tree", env={"GIT_INDEX_FILE": tmp_idx_path}).decode().strip()
        finally:
            if os.path.exists(tmp_idx_path):
                os.unlink(tmp_idx_path)

        init_commit = (
            mb.git("commit-tree", empty_tree, "-m", "[BIOS #0000] INIT motherboard bus")
            .decode()
            .strip()
        )
        mb.git("push", "origin", f"{init_commit}:refs/heads/{mb.branch}")
        mb.fetch()


def power_on(repo_dir: str = ".", branch: str = "hw-bus") -> None:
    mb = GitMotherboard(repo_dir=repo_dir, branch=branch)
    _ensure_bus_branch(mb)

    # 1. cpu.bin (16B): PC=0x0200, SP=0x01FF, FLAGS=0, STATUS=0, R0..R7=0, CYCLES=0
    cpu_bin = bytearray(CHIP_SIZES["cpu.bin"])
    struct.pack_into("<HH", cpu_bin, 0x00, 0x0200, 0x01FF)

    # 2. ram.bin (4096B): BIOS font at 0x0000..0x004F
    ram_bin = bytearray(CHIP_SIZES["ram.bin"])
    ram_bin[0 : len(BIOS_FONT)] = BIOS_FONT

    # 3. vram.bin (256B), disk.bin (65536B), io.bin (16B)
    vram_bin = bytes(CHIP_SIZES["vram.bin"])
    disk_bin = bytes(CHIP_SIZES["disk.bin"])
    io_bin = bytes(CHIP_SIZES["io.bin"])

    sha = mb.commit_chips(
        {
            "cpu.bin": bytes(cpu_bin),
            "ram.bin": bytes(ram_bin),
            "vram.bin": vram_bin,
            "disk.bin": disk_bin,
            "io.bin": io_bin,
        },
        "[BIOS #0001] POWER ON -> cpu.bin, ram.bin, vram.bin, disk.bin, io.bin",
    )
    print(f"Hardware powered on! Commit {sha[:7]} pushed to origin/{branch}")


if __name__ == "__main__":
    power_on()
