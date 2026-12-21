"""Materialize a RAM image locally while committing every guest write through Git."""

import os
import subprocess
import tempfile


class GitBusRAM:
    """
    Git-attached RAM:
      - `ram.bin` is NEVER directly written to by Python.
      - Every write commits & pushes straight to the Git remote via Git plumbing.
      - `ram.bin` is materialized locally solely by pulling from the Git remote.
    """

    def __init__(
        self,
        filename: str = "ram.bin",
        size_bytes: int = 16384,  # 256 blocks * 64 bytes
        repo_dir: str = ".",
        branch: str = "ram-bus",
        pull_on_read: bool = False,
    ):
        self.filename = filename
        self.repo_dir = os.path.abspath(repo_dir)
        self.filepath = os.path.join(self.repo_dir, filename)
        self.size = size_bytes
        self.branch = branch
        self.pull_on_read = pull_on_read

        self._bootstrap_or_pull()

    def _git(
        self,
        *args: str,
        input_bytes: bytes | None = None,
        env: dict[str, str] | None = None,
    ) -> bytes:
        full_env = os.environ.copy()
        if env:
            full_env.update(env)
        res = subprocess.run(
            ["git", *args],
            cwd=self.repo_dir,
            input=input_bytes,
            capture_output=True,
            env=full_env,
            check=True,
        )
        return res.stdout

    def _bootstrap_or_pull(self) -> None:
        """Ensure `ram.bin` exists on the remote branch, then pull it down."""
        remote_ref = f"refs/heads/{self.branch}"
        if not self._git("ls-remote", "--heads", "origin", remote_ref).strip():
            self._create_remote_branch()

        self._git("fetch", "origin", self.branch)
        if not self._git(
            "ls-tree",
            "--name-only",
            f"origin/{self.branch}",
            "--",
            self.filename,
        ).strip():
            self._commit_and_push_image(
                bytes(self.size),
                f"[BUS INIT] allocate {self.size}B ({self.filename})",
            )
            self._git("fetch", "origin", self.branch)
        self._checkout_ram()

    def _create_remote_branch(self) -> None:
        """Create an empty root commit so the first RAM image has a branch parent."""
        remote_ref = f"refs/heads/{self.branch}"
        with tempfile.NamedTemporaryFile(delete=False) as tmp_idx:
            tmp_idx_path = tmp_idx.name
        os.unlink(tmp_idx_path)

        try:
            empty_tree = self._git(
                "write-tree",
                env={"GIT_INDEX_FILE": tmp_idx_path},
            ).decode().strip()
        finally:
            if os.path.exists(tmp_idx_path):
                os.unlink(tmp_idx_path)

        root_commit = self._git(
            "commit-tree",
            empty_tree,
            "-m",
            f"[BUS INIT] create {self.branch}",
        ).decode().strip()
        self._git("push", "origin", f"{root_commit}:{remote_ref}")

    def pull_ram(self) -> None:
        """Fetch remote repo state and let Git materialize `ram.bin` on disk."""
        self._git("fetch", "origin", self.branch)
        self._checkout_ram()

    def _checkout_ram(self) -> None:
        self._git("checkout", f"origin/{self.branch}", "--", self.filename)

    def _commit_and_push_image(self, image_bytes: bytes, message: str) -> None:
        """Push a full RAM image directly to the Git remote without touching local disk."""
        remote_ref = f"origin/{self.branch}"
        parent_commit = self._git("rev-parse", remote_ref).decode().strip()

        blob_sha = (
            self._git("hash-object", "-w", "--stdin", input_bytes=image_bytes)
            .decode()
            .strip()
        )

        with tempfile.NamedTemporaryFile(delete=False) as tmp_idx:
            tmp_idx_path = tmp_idx.name
        os.unlink(tmp_idx_path)

        try:
            idx_env = {"GIT_INDEX_FILE": tmp_idx_path}
            self._git("read-tree", parent_commit, env=idx_env)
            self._git(
                "update-index",
                "--add",
                "--cacheinfo",
                f"100644,{blob_sha},{self.filename}",
                env=idx_env,
            )
            tree_sha = self._git("write-tree", env=idx_env).decode().strip()
        finally:
            if os.path.exists(tmp_idx_path):
                os.unlink(tmp_idx_path)

        new_commit = (
            self._git("commit-tree", tree_sha, "-p", parent_commit, "-m", message)
            .decode()
            .strip()
        )
        self._git("push", "origin", f"{new_commit}:refs/heads/{self.branch}")

    def write(self, offset: int, data: bytes, label: str = "") -> None:
        """Write bytes by pushing to the Git repo first, then pulling into `ram.bin`."""
        if offset < 0 or offset + len(data) > self.size:
            raise IndexError(
                f"RAM write out of bounds: offset={offset}, len={len(data)}, size={self.size}"
            )

        self._git("fetch", "origin", self.branch)
        remote_ref = f"origin/{self.branch}"
        current = bytearray(self._git("show", f"{remote_ref}:{self.filename}"))

        if len(current) < self.size:
            current.extend(b"\x00" * (self.size - len(current)))
        else:
            current = current[: self.size]

        current[offset : offset + len(data)] = data
        tag = f" ({label})" if label else ""
        msg = f"[BUS WRITE] 0x{offset:04X} <- {data.hex(' ').upper()}{tag}"

        self._commit_and_push_image(bytes(current), msg)
        self.pull_ram()

    def read(self, offset: int, length: int) -> bytes:
        """Read bytes from the Git-populated `ram.bin` file."""
        if offset < 0 or length < 0 or offset + length > self.size:
            raise IndexError(
                f"RAM read out of bounds: offset={offset}, len={length}, size={self.size}"
            )

        if self.pull_on_read:
            self.pull_ram()

        with open(self.filepath, "rb") as f:
            f.seek(offset)
            return f.read(length)
