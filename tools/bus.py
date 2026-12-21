"""Read and atomically update named hardware-chip blobs on a Git branch."""

import os
import subprocess
import tempfile
import time

CHIP_SIZES = {
    "cpu.bin": 16,
    "ram.bin": 4096,
    "vram.bin": 256,
    "disk.bin": 65536,
    "io.bin": 16,
}


class GitMotherboard:
    """Interface to chip files stored on one Git branch.

    Reads come from the fetched ``origin/<branch>`` ref. Writes create a Git
    commit containing updated chip files and push it; they do not edit the
    user's checked-out files.
    """

    def __init__(self, repo_dir: str = ".", branch: str = "hw-bus"):
        self.repo_dir = os.path.abspath(repo_dir)
        self.branch = branch

    def git(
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

    def fetch(self) -> None:
        self.git("fetch", "origin", self.branch)

    def read_chip(self, chip_name: str, fetch_first: bool = True) -> bytearray:
        """Return a mutable chip image, padding or truncating fixed-size chips."""
        if fetch_first:
            self.fetch()
        raw = self.git("show", f"origin/{self.branch}:{chip_name}")
        expected = CHIP_SIZES.get(chip_name)
        buf = bytearray(raw)
        if expected is not None:
            if len(buf) < expected:
                buf.extend(b"\x00" * (expected - len(buf)))
            else:
                buf = buf[:expected]
        return buf

    def commit_chips(
        self,
        updates: dict[str, bytes],
        message: str,
        max_retries: int = 12,
    ) -> str:
        """
        Atomically commit & push updated chip images without touching the worktree.

        A temporary Git index builds the new tree from the branch's current
        commit. If a concurrent device wins the push race, fetch and retry.
        """
        if max_retries < 1:
            raise ValueError("max_retries must be at least 1")

        for attempt in range(max_retries):
            self.fetch()
            remote_ref = f"origin/{self.branch}"
            parent_commit = self.git("rev-parse", remote_ref).decode().strip()

            with tempfile.TemporaryDirectory(prefix="git-bus-commit-") as temp_dir:
                # A private index stages chip blobs without checking them out locally.
                index_path = os.path.join(temp_dir, "index")
                update_items = list(updates.items())
                blob_paths = []
                for index, (_, data) in enumerate(update_items):
                    blob_path = os.path.join(temp_dir, f"blob-{index}")
                    with open(blob_path, "wb") as blob_file:
                        blob_file.write(data)
                    blob_paths.append(blob_path)

                blob_ids = self.git(
                    "hash-object",
                    "-w",
                    "--stdin-paths",
                    input_bytes=b"".join(
                        os.fsencode(path) + b"\n" for path in blob_paths
                    ),
                ).decode().splitlines()
                if len(blob_ids) != len(update_items):
                    raise RuntimeError("Git returned an unexpected number of blob IDs")

                idx_env = {"GIT_INDEX_FILE": index_path}
                self.git("read-tree", parent_commit, env=idx_env)
                index_info = b"".join(
                    b"100644 "
                    + blob_id.encode("ascii")
                    + b"\t"
                    + os.fsencode(filename)
                    + b"\0"
                    for (filename, _), blob_id in zip(update_items, blob_ids)
                )
                self.git(
                    "update-index",
                    "-z",
                    "--index-info",
                    input_bytes=index_info,
                    env=idx_env,
                )
                tree_sha = self.git("write-tree", env=idx_env).decode().strip()

            new_commit = (
                self.git("commit-tree", tree_sha, "-p", parent_commit, "-m", message)
                .decode()
                .strip()
            )

            try:
                self.git("push", "origin", f"{new_commit}:refs/heads/{self.branch}")
                return new_commit
            except subprocess.CalledProcessError as error:
                output = b"\n".join(
                    part for part in (error.stdout, error.stderr) if part
                )
                details = output.decode("utf-8", errors="replace").strip()
                retryable = any(
                    marker in output.lower()
                    for marker in (b"fetch first", b"non-fast-forward", b"stale info")
                )
                if not retryable or attempt == max_retries - 1:
                    reason = details or str(error)
                    raise RuntimeError(
                        f"Git push to origin/{self.branch} failed "
                        f"after {attempt + 1} attempt(s):\n{reason}"
                    ) from error
                time.sleep(min(0.25 * (2**attempt), 2.0))
        raise RuntimeError("Unreachable")
