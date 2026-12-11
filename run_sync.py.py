from git_ram import GitBackedFileRAM

ram = GitBackedFileRAM(
    filepath="ram.bin",
    size_bytes=16384,
    repo_dir=".",
    auto_git=False,
)

# Pull latest remote state before reading
ram.sync_pull()
current_cmd = ram.read(0x0040, 16)

# Perform multiple local writes first
ram.write(0x0000, b"\x01")
ram.write(0x0080, b"BATCH_UPDATE")

# Push once after the batch finishes
ram.sync_push("ram: batch update status and data")