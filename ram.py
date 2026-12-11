class ByteRAM:
    def __init__(self, size_bytes: int):
        self.size = size_bytes
        self.mem = bytearray(size_bytes)

    def _check_bounds(self, offset: int, length: int) -> None:
        if offset < 0 or length < 0 or offset + length > self.size:
            raise IndexError(f"Memory access out of bounds: offset={offset}, length={length}, size={self.size}")

    def write(self, offset: int, data: bytes) -> None:
        self._check_bounds(offset, len(data))
        self.mem[offset : offset + len(data)] = data

    def read(self, offset: int, length: int) -> bytes:
        self._check_bounds(offset, length)
        return bytes(self.mem[offset : offset + length])


ram = ByteRAM(1024)  # 1 KB simulated RAM
ram.write(16, b"HELLO")
print(ram.read(16, 5))  # b"HELLO"