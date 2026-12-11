import os
import subprocess


class GitBackedFileRAM:
    def __init__(
        self,
        filepath: str = "ram.bin",
        size_bytes: int = 16384,  # 256 blocks * 64 bytes
        repo_dir: str = ".",
        auto_git: bool = False,
    ):
        self.filepath = filepath
        self.size = size_bytes
        self.repo_dir = repo_dir
        self.auto_git = auto_git
        self._init_file()

    def _init_file(self) -> None:
        parent = os.path.dirname(os.path.abspath(self.filepath))
        if parent:
            os.makedirs(parent, exist_ok=True)

        if not os.path.exists(self.filepath):
            with open(self.filepath, "wb") as f:
                f.write(b"\x00" * self.size)
        elif os.path.getsize(self.filepath) != self.size:
            with open(self.filepath, "r+b") as f:
                f.truncate(self.size)

    def _check_bounds(self, offset: int, length: int) -> None:
        if offset < 0 or length < 0 or offset + length > self.size:
            raise IndexError(
                f"Out of bounds: offset={offset}, length={length}, size={self.size}"
            )

    def _git(self, *args: str) -> None:
        subprocess.run(["git", *args], cwd=self.repo_dir, check=True)

    def sync_pull(self) -> None:
        self._git("pull", "--ff-only")
        self._init_file()

    def sync_push(self, message: str = "ram: update memory image") -> None:
        self._git("add", self.filepath)
        status = subprocess.run(
            ["git", "status", "--porcelain", self.filepath],
            cwd=self.repo_dir,
            capture_output=True,
            text=True,
            check=True,
        )
        if status.stdout.strip():
            self._git("commit", "-m", message)
            self._git("push")

    def write(self, offset: int, data: bytes, commit_msg: str | None = None) -> None:
        self._check_bounds(offset, len(data))
        if self.auto_git:
            self.sync_pull()

        with open(self.filepath, "r+b") as f:
            f.seek(offset)
            f.write(data)

        if self.auto_git:
            msg = commit_msg or f"ram: write {len(data)}B at 0x{offset:04x}"
            self.sync_push(msg)

    def read(self, offset: int, length: int) -> bytes:
        self._check_bounds(offset, length)
        if self.auto_git:
            self.sync_pull()

        with open(self.filepath, "rb") as f:
            f.seek(offset)
            return f.read(length)

    @classmethod
    def from_block_files(
        cls,
        mem_dir: str = "memory",
        num_blocks: int = 256,
        block_size: int = 64,
        filepath: str = "ram.bin",
        repo_dir: str = ".",
        auto_git: bool = False,
    ) -> "GitBackedFileRAM":
        total_size = num_blocks * block_size
        image = bytearray(total_size)

        for i in range(num_blocks):
            block_path = os.path.join(mem_dir, f"block{i}.txt")
            if os.path.exists(block_path):
                with open(block_path, "rb") as f:
                    raw = f.read(block_size)
                start = i * block_size
                image[start : start + len(raw)] = raw

        parent = os.path.dirname(os.path.abspath(filepath))
        if parent:
            os.makedirs(parent, exist_ok=True)

        with open(filepath, "wb") as out:
            out.write(image)

        return cls(
            filepath=filepath,
            size_bytes=total_size,
            repo_dir=repo_dir,
            auto_git=auto_git,
        )


if __name__ == "__main__":
    # 1. Pack 256 block*.txt files into ram.bin (256 * 64 = 16,384 bytes).
    #    Keep auto_git=False while testing locally so you don't spam commits/pushes.
    ram = GitBackedFileRAM.from_block_files(
        mem_dir="memory",
        num_blocks=256,
        block_size=64,
        filepath="ram.bin",
        auto_git=False,
    )

    # 2. Byte-addressable read/write
    ram.write(0, b"BOOT")
    ram.write(64, b"BLOCK_1_DATA")
    print("Offset 0..4:", ram.read(0, 4))
    print("Offset 64..76:", ram.read(64, 12))

    # 3. Optional manual Git sync when ready:
    # ram.sync_pull()
    # ram.sync_push("ram: initial packed image")