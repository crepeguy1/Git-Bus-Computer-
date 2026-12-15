from git_ram import GitBackedFileRAM

ram = GitBackedFileRAM(filepath="ram.bin", size_bytes=16384, auto_git=False)

ram.write(64, b"HELLO_RAM")
assert ram.read(64, 9) == b"HELLO_RAM"

try:
    ram.read(16380, 10)
    raise AssertionError("Expected IndexError")
except IndexError as exc:
    print("Bounds check passed:", exc)

print("Local test passed.")