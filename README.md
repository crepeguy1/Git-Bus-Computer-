# GitBusRAM 🧠🔌

**Git-attached RAM** — because why use DDR5 when you can use `git push` as your memory bus?

`GitBusRAM` turns a remote Git repository into a byte-addressable virtual RAM chip. Instead of writing directly to disk or memory, every write commits and pushes raw bytes straight to a Git remote via low-level Git plumbing (`hash-object`, `update-index`, `write-tree`, `commit-tree`), and the remote repository delivers the updated state back down into a local `ram.bin` file.

Includes `TinyGitCPU`, a virtual 8-bit CPU that computes Fibonacci numbers using your Git repo as system memory.

---

## How It Works

```text
┌─────────────────────┐
│    TinyGitCPU       │
└──────────┬──────────┘
           │ 1. ram.write(offset, bytes)
           │    (Never writes to ram.bin directly)
           ▼
┌─────────────────────┐
│   Git Remote Repo   │  ◄── Source of Truth ("Hardware RAM")
│   (branch: ram-bus) │      Every write = 1 Git commit + push
└──────────┬──────────┘
           │ 2. git fetch + checkout origin/ram-bus -- ram.bin
           ▼
┌─────────────────────┐
│    local ram.bin    │  ◄── Emulated RAM chip (16 KB)
└──────────┬──────────┘
           │ 3. ram.read(offset, length)
           ▼
┌─────────────────────┐
│    TinyGitCPU       │
└─────────────────────┘
```

---

## Setup & Run

### 1. Create the Orphan `ram-bus` Branch (One-Time Setup)
Keep memory commits separate from `main` so your project history stays clean:

```bash
git checkout --orphan ram-bus
git commit --allow-empty -m "[BUS INIT] power on git memory bus"
git push -u origin ram-bus
git checkout main
```

### 2. Run the CPU Demo
```bash
python main.py
```

### 3. Inspect the Live Memory Bus Trace
Every RAM write shows up as a commit on `origin/ram-bus`:

```bash
git fetch origin ram-bus
git log origin/ram-bus --oneline
```

---

## Performance Specs

| Metric | DDR5 RAM | `GitBusRAM` |
| :--- | :--- | :--- |
| **Write Latency** | ~10 ns | ~1,000 ms |
| **Throughput** | ~50 GB/s | ~8 KB/s |
| **Persistence** | Volatile | Hosted on GitHub |

## Future updates
Planning on possibly emulating a whole computer with this project, but for now, this is what it will be for a bit