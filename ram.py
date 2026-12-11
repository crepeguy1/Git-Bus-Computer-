import subprocess
import os

MEM_DIR = "memory"

def git_run(cmd):
    subprocess.run(cmd, check=True)

def write_block(block_id, data):
    path = os.path.join(MEM_DIR, f"block{block_id}.txt")

    # Ensure memory directory + file exist
    os.makedirs(MEM_DIR, exist_ok=True)
    open(path, "a").close()

    # Write data
    with open(path, "w") as f:
        f.write(data)

    git_run(["git", "add", path])
    git_run(["git", "commit", "-m", f"write block {block_id}", "--only", path])
    git_run(["git", "push"])

    print(f"[WRITE] Block {block_id} updated and synced.")
    
def read_block(block_id):
    git_run(["git", "pull"])
    path = os.path.join(MEM_DIR, f"block{block_id}.txt")
    with open(path, "r") as f:
        data = f.read()
    print(f"[READ] Block {block_id} loaded from GitHub.")
    return data

write_block(0, "Hello from Git-powered RAM!")
print(read_block(0))