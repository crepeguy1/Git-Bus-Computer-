"""Expose large PC devices as lazily loaded, page-sized Git blobs."""

import subprocess
from math import ceil
from typing import TypeAlias

from pc.hardware_profile import DISK_CAPACITY_BYTES, RAM_CAPACITY_BYTES
from tools.bus import GitMotherboard

PAGE_SIZE = 4096
ImageBuffer: TypeAlias = bytes | bytearray | memoryview


class GitSparseDevice:
    """A page-addressable Git device; absent pages read as zero and dirty pages commit.

    RAM and disk can be much larger than their contents. Keeping them in pages
    means only changed pages need new Git blobs.
    """

    def __init__(
        self,
        motherboard: GitMotherboard,
        device_name: str,
        capacity_bytes: int,
        page_size: int = PAGE_SIZE,
    ) -> None:
        valid_name = all(char in "abcdefghijklmnopqrstuvwxyz0123456789-" for char in device_name)
        if not device_name or not valid_name:
            raise ValueError("device_name must contain lowercase letters, digits, or hyphens")
        if capacity_bytes <= 0:
            raise ValueError("capacity_bytes must be positive")
        if page_size <= 0:
            raise ValueError("page_size must be positive")

        self.motherboard = motherboard
        self.device_name = device_name
        self.capacity_bytes = capacity_bytes
        self.page_size = page_size
        self._pages: dict[int, bytearray] = {}
        self._dirty_pages: set[int] = set()
        self._loaded_all = False
        self.motherboard.fetch()

    def _page_path(self, page_number: int) -> str:
        return f"pc/{self.device_name}/page-{page_number:016x}.bin"

    def _load_page(self, page_number: int) -> bytearray:
        page = self._pages.get(page_number)
        if page is not None:
            return page

        path = self._page_path(page_number)
        spec = f"origin/{self.motherboard.branch}:{path}"
        try:
            raw = self.motherboard.git("show", spec)
        except subprocess.CalledProcessError as exc:
            stderr = exc.stderr or b""
            # A missing sparse page is logical zero-filled storage; other Git errors matter.
            if b"does not exist in" not in stderr:
                raise
            raw = bytes(self.page_size)

        if len(raw) != self.page_size:
            raise ValueError(
                f"Git page {path} has {len(raw)} bytes; expected {self.page_size}"
            )
        page = bytearray(raw)
        self._pages[page_number] = page
        return page

    def read(self, offset: int, length: int) -> bytes:
        self._validate_range(offset, length)
        if length == 0:
            return b""

        result = bytearray()
        end = offset + length
        while offset < end:
            page_number, page_offset = divmod(offset, self.page_size)
            page = self._load_page(page_number)
            count = min(end - offset, self.page_size - page_offset)
            result.extend(page[page_offset : page_offset + count])
            offset += count
        return bytes(result)

    def write(self, offset: int, data: bytes) -> None:
        self._validate_range(offset, len(data))
        end = offset + len(data)
        data_offset = 0
        while offset < end:
            page_number, page_offset = divmod(offset, self.page_size)
            page = self._load_page(page_number)
            count = min(end - offset, self.page_size - page_offset)
            page[page_offset : page_offset + count] = data[
                data_offset : data_offset + count
            ]
            self._dirty_pages.add(page_number)
            offset += count
            data_offset += count

    def read_image(self) -> bytearray:
        image = bytearray(self.capacity_bytes)
        prefix = f"pc/{self.device_name}/page-"
        paths = self.motherboard.git(
            "ls-tree",
            "-r",
            "--name-only",
            f"origin/{self.motherboard.branch}",
            f"pc/{self.device_name}",
        ).decode().splitlines()
        page_count = ceil(self.capacity_bytes / self.page_size)

        for path in paths:
            if not path.startswith(prefix) or not path.endswith(".bin"):
                raise ValueError(f"Unexpected path in sparse device tree: {path}")
            try:
                page_number = int(path[len(prefix) : -4], 16)
            except ValueError as exc:
                raise ValueError(f"Invalid sparse page path: {path}") from exc
            if page_number < 0 or page_number >= page_count:
                raise ValueError(f"Sparse page exceeds device capacity: {path}")

            page = self._load_page(page_number)
            offset = page_number * self.page_size
            count = min(self.page_size, self.capacity_bytes - offset)
            image[offset : offset + count] = page[:count]

        self._loaded_all = True
        return image

    def update_from_image(self, image: ImageBuffer) -> None:
        if len(image) != self.capacity_bytes:
            raise ValueError(
                f"Memory image must be exactly {self.capacity_bytes} bytes; got {len(image)}"
            )
        if not self._loaded_all:
            # Load existing pages first so a zero-filled image cannot erase unseen data.
            self.read_image()

        view = memoryview(image)
        page_count = ceil(self.capacity_bytes / self.page_size)
        zero_page = bytes(self.page_size)
        for page_number in range(page_count):
            offset = page_number * self.page_size
            count = min(self.page_size, self.capacity_bytes - offset)
            updated = bytes(view[offset : offset + count])
            if count < self.page_size:
                updated += bytes(self.page_size - count)

            current = self._pages.get(page_number)
            if (current is None and updated != zero_page) or (
                current is not None and updated != current
            ):
                self._pages[page_number] = bytearray(updated)
                self._dirty_pages.add(page_number)

    def commit(
        self,
        message: str,
        additional_updates: dict[str, bytes] | None = None,
    ) -> str | None:
        updates = {
            self._page_path(page_number): bytes(self._pages[page_number])
            for page_number in sorted(self._dirty_pages)
        }
        if additional_updates:
            updates.update(additional_updates)
        if not updates:
            return None

        commit_sha = self.motherboard.commit_chips(updates, message)
        self._dirty_pages.clear()
        return commit_sha

    def _validate_range(self, offset: int, length: int) -> None:
        if offset < 0 or length < 0 or offset > self.capacity_bytes - length:
            raise IndexError(
                f"Device access out of bounds: offset={offset}, len={length}, "
                f"capacity={self.capacity_bytes}"
            )
