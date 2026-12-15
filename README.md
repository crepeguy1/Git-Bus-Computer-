# Git-Bus Computer 🖥️🔌

**A complete, multi-chip virtual computer where a Git repository is the motherboard bus.**

Instead of DDR5 RAM, PCIe lanes, or local display memory, every hardware chip in this machine communicates **strictly through atomic Git commits and pulls** on an orphan `hw-bus` branch. Each chip is written in a different language suited to its hardware role—and every single clock cycle, keypress, disk DMA transfer, and frame buffer update is permanently recorded in `git log`.

---

## Hardware Architecture

```text
                  ┌──────────────────────────────────────────────┐
                  │           GIT REPO (MOTHERBOARD BUS)         │
                  │               branch: hw-bus                 │
                  │                                              │
                  │  ├── cpu.bin   (16 B)   Registers & Flags    │
                  │  ├── ram.bin   (4 KB)   System Memory        │
                  │  ├── vram.bin  (256 B)  64×32 Framebuffer    │
                  │  ├── disk.bin  (64 KB)  128×512B Block Disk  │
                  │  └── io.bin    (16 B)   Keyboard & DMA MMIO  │
                  └───▲────────▲────────▲────────▲────────▲──────┘
                      │        │        │        │        │
         ┌────────────┘        │        │        │        └────────────┐
         │                     │        │        │                     │
  ┌──────┴──────┐       ┌──────┴─────┐ ┌┴───────┐ ┌──────┴─────┐ ┌─────┴──────┐
  │  CPU Core   │       │  RAM Chip  │ │  GPU   │ │ Disk / DMA │ │ Keyboard & │
  │     (C)     │       │  (Git-Bus) │ │(Web/JS)│ │  (Python)  │ │ Assembler  │
  └──────┬──────┘       └────────────┘ └────────┘ └────────────┘ │  (Python)  │
         │                                                       └────────────┘
  ┌──────┴──────┐
  │ Bus Driver  │
  │   (Rust)    │
  └─────────────┘
```

### Chipset & Languages

| Hardware Component | Language | Source | Bus File | Role |
| :--- | :--- | :--- | :--- | :--- |
| **CPU Core** | **C** | `cpu/cpu.c` | `cpu.bin` (16 B) | 32-bit fixed-width ISA, 8 registers (`R0`–`R7`), ALU flags, call stack, XOR sprite blitting (`DRAW`). |
| **Motherboard Bus** | **Rust** | `bus/src/main.rs` | `hw-bus` branch | Links the C CPU via `unsafe extern "C"` FFI and atomically commits dirty `.bin` trees via Git plumbing. |
| **Browser CRT GPU** | **HTML5 / JS** | `gpu/` | `vram.bin` (256 B) | Renders the 64×32 monochrome framebuffer on a phosphor CRT `<canvas>` with a Git commit time-travel scrubber. |
| **Storage & DMA** | **Python** | `disk/dma_controller.py` | `disk.bin` (64 KB) | Watches `io.bin` DMA registers and transfers 512-byte sectors between `disk.bin` and `ram.bin`. |
| **Keyboard I/O** | **Python** | `io/keyboard.py` | `io.bin` (16 B) | Captures `W`/`A`/`S`/`D` keypresses and pushes hardware scancodes over Git. |
| **Assembler & BIOS** | **Python** | `tools/` | `ram.bin` (4 KB) | Cold-boots the hardware (`power_on.py`) with a 4×5 hex font and compiles `.asm` programs (`asm.py`). |

---

## Project Structure

```text
git-ram/
├── bus/                  # Rust motherboard controller + C FFI build script
│   ├── build.rs
│   ├── Cargo.toml
│   └── src/main.rs
├── cpu/                  # C 32-bit ISA processor core
│   ├── cpu.h
│   └── cpu.c
├── disk/                 # Python DMA block storage controller
│   └── dma_controller.py
├── docs/                 # Hardware ABI specification & roadmap
│   ├── ROADMAP.md
│   └── SPEC.md
├── gpu/                  # Live HTML5 Canvas CRT monitor & time-travel debugger
│   ├── index.html
│   ├── style.css
│   └── gpu.js
├── io/                   # Terminal keyboard interrupt controller
│   └── keyboard.py
├── programs/             # Custom assembly programs
│   ├── hello_sprite.asm  # Renders an 8×8 smiley sprite and halts
│   └── move_sprite.asm   # Interactive WASD-controlled sprite loop
└── tools/                # Git plumbing driver, cold-boot BIOS, and two-pass assembler
    ├── bus.py
    ├── power_on.py
    └── asm.py
```

---

## Quick Start

### Prerequisites
* **Git** (configured with push access to your remote repository)
* **Python 3.10+**
* **Rust (`cargo`) + C compiler (`gcc` / MSVC)**

### 1. Power On the Motherboard (`hw-bus`)
Initializes the orphan `hw-bus` branch with zeroed hardware chips and loads the built-in 4×5 hex BIOS font into `ram.bin`:
```bash
python tools/power_on.py
```

### 2. Assemble & Flash a Program
Compile an assembly program into 32-bit machine code and flash it onto `ram.bin` at `0x0200`:
```bash
python tools/asm.py programs/move_sprite.asm --flash
```

### 3. Boot the C/Rust CPU & Peripherals
Open terminals for each hardware component:
```bash
# Terminal 1: Start the C CPU + Rust Git-Bus controller
cd bus && cargo run

# Terminal 2: Start the Keyboard I/O controller (press W, A, S, D to move the sprite)
python io/keyboard.py

# Terminal 3 (optional): Start the DMA Storage controller
python disk/dma_controller.py
```

### 4. Open the Live CRT Monitor (`gpu/index.html`)
Open `gpu/index.html` in any browser (or host `/gpu` via **GitHub Pages**):
* Toggle **`● LIVE: ON (3s)`** to watch the screen update in real time as commits land on `hw-bus`.
* Use the **Time-Travel Slider** (`◀ Prev` / `Next ▶`) to scrub backward and forward through every commit in `hw-bus` and inspect the CPU registers (`PC`, `SP`, `FLAGS`, `R0`–`R7`) at any cycle.

---

## Logic Analyzer (`git log`)

Because every hardware bus write is an atomic Git commit on `hw-bus`, `git log` doubles as a cycle-accurate logic analyzer:

```text
e975e4d [CPU  #0007] HALT -> cpu.bin
8cab056 [CPU  #0006] DRAW (28, 12) h=8 -> cpu.bin, vram.bin
4f12a90 [CPU  #0005] LDI R7, 0x02 -> cpu.bin
3d89c11 [CPU  #0004] LDI R6, 0x18 -> cpu.bin
1a77b02 [CPU  #0001] CLS -> cpu.bin, vram.bin
9c04e88 [ASM  #0001] FLASH programs/hello_sprite.asm (36B) -> ram.bin@0x0200, cpu.bin
0f51d23 [BIOS #0001] POWER ON -> cpu.bin, ram.bin, vram.bin, disk.bin, io.bin
```

---

## Performance Specs

| Metric | Modern PC | Git-Bus Computer |
| :--- | :--- | :--- |
| **Clock Speed** | ~4.5 GHz | ~0.8 Hz |
| **Bus Latency** | ~10 nanoseconds | ~1,200 milliseconds |
| **Storage Capacity** | 1 TB NVMe | 64 KB (`disk.bin`) |
| **Display** | 4K @ 144 Hz | 64×32 monochrome @ 0.3 FPS |
| **Time-Travel Debugging** | Requires specialized hardware | `git checkout <sha>` |

---

## Disclaimer
Built as an experimental "I wonder if I could actually make this work" systems project. Please do not use GitHub as a system bus in production.
