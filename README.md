# Git-Bus Computer 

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
│   ├── fibonacci.asm     # Computes ten Fibonacci numbers into RAM
│   ├── hello_sprite.asm  # Renders an 8×8 smiley sprite and halts
│   └── move_sprite.asm   # Interactive WASD-controlled sprite loop
└── tools/                # Git plumbing driver, cold-boot BIOS, and two-pass assembler
    ├── bus.py
    ├── power_on.py
    └── asm.py
```

---

## Quick Start

For the full Windows-first setup, controls, troubleshooting, and x86 prototype instructions, see the [Git-RAM Usage Guide](docs/usage.md).

On Windows, run [`start_git_ram.bat`](start_git_ram.bat) to reset the bus, flash the interactive sprite demo, and open the CPU, keyboard, and live GPU in separate windows. The script asks before resetting the hardware images.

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
# Terminal 1: Start the C CPU + Rust Git-Bus controller (64 instructions per Git push)
cd bus && cargo run -- --batch-cycles 64

# Terminal 2: Start the Keyboard I/O controller (press W, A, S, D to move the sprite)
python io/keyboard.py

# Terminal 3 (optional): Start the DMA Storage controller
python disk/dma_controller.py
```
The bus commits one Git snapshot per batch by default to avoid pushing/authenticating on every CPU instruction. For cycle-by-cycle Git history, run `cargo run -- --batch-cycles 1`; this intentionally produces a remote push for every instruction.

### 4. Open the Live CRT Monitor (`gpu/index.html`)
Open `gpu/index.html` in any browser (or host `/gpu` via **GitHub Pages**):
* Toggle **`● LIVE: ON (3s)`** to watch the screen update in real time as commits land on `hw-bus`.
* Use the **Time-Travel Slider** (`◀ Prev` / `Next ▶`) to scrub backward and forward through every commit in `hw-bus` and inspect the CPU registers (`PC`, `SP`, `FLAGS`, `R0`–`R7`) at any cycle.
* Live polling reads the current chip files directly from the branch; commit-history browsing uses GitHub's unauthenticated API quota and may be limited independently.

### Doom-inspired Raycaster

The original Doom executable is not compatible with this 8-bit, 4 KB-RAM virtual computer. To demonstrate a first-person game on its existing 64×32 display, a small Python raycaster writes frames to `vram.bin` through the Git bus. It uses a custom maze and no Doom assets.

After powering on the `hw-bus` branch, start the keyboard and raycaster in separate terminals:
```bash
python io/keyboard.py
python tools/doom.py
```
Use **W/S** to move and **A/D** to turn. View the output with `gpu/index.html`. Do not run the regular CPU at the same time; both would write `vram.bin`. The Git-backed frame rate will be slow.

### Experimental Git-Bus x86 PC Core

The x86 experiment is integrated with the same `hw-bus` branch, independently of the original 8-bit CPU. It stores a 54-byte x86 register image in `pc-cpu.bin`, 1 MiB of real-mode memory in `pc-ram.bin`, and a 1.44 MiB floppy image in `pc-floppy.img`. The boot sector loads a second stage; that guest code requests a kernel sector through the emulated disk-read hook, enters protected mode, and hands CPU and RAM state to the separate 32-bit IA-32 core.

This is a limited one-way boot-time bridge, not a unified CPU or complete BIOS/bootable PC. The emulator still lacks general PC peripherals, paging, hardware interrupt delivery and exceptions, most x86 instructions, a compatible operating system, and game compatibility.

For the x86 PC, `python -m pc.display --repo . --branch hw-bus` opens a separate native text window. The current BIOS teletype writes to the Git-backed 80×25 text buffer in `pc-ram.bin`; the window only displays that text state and is not a VGA graphics accelerator. This is separate from the original computer's browser-based CRT monitor. On Windows, [`start_pc_text_display.bat`](start_pc_text_display.bat) confirms before resetting the PC demo state, imports the local boot image, opens the display, and runs the current 12,000-instruction text-output probe. It writes commits to `origin/hw-bus` and does not boot DOS or Windows.

### Experimental Halo PC Minimum Hardware Profile

`pc/hardware_profile.py` records the minimum target for the 2003 Windows PC release of Halo: 32-bit x86 (Pentium II/Athlon class), 128 MiB RAM, 1.2 GB disk, and a 32 MiB T&L-capable DirectX 8.1-era GPU. `pc/sparse_device.py` provides sparse Git-backed RAM and disk at those capacities. A separate [32-bit x86 CPU prototype](pc/ia32_cpu.c) now supports a minimal GDT-based protected-mode transition alongside common register, memory, branch, and stack operations. It is not a compatible PC emulator: paging, interrupts, most x86 instructions, BIOS, the required operating system, and GPU are still missing. See the [hardware specification](docs/spec.md) for details.

The staged plan from this prototype to running the Windows PC game is in the separate [Halo roadmap](docs/halo-roadmap.md). FreeDOS is only an optional boot diagnostic; the game requires a Windows and DirectX-compatible platform.

The boot demo loads its second stage from the Git-backed floppy, then has guest code request the kernel from the sparse Git-backed hard disk through an IVT-dispatched BIOS handler. Real-mode `INT`/`IRET` and flag-stack operations are implemented for this path; the handler still uses a private host-assisted disk-service trap. It runs a tiny kernel after a protected-mode handoff, not a full operating system. See the [usage guide](docs/usage.md) for commands and current limitations.

The demo commands below write to `origin/hw-bus`. Run them only when that remote branch is the one you intend to change:
```bash
# Explicitly initialize/reset the x86 demo machine at the BIOS reset vector.
python -m pc.run --init-demo

# Execute the demo in two-instruction Git snapshots (the demo halts after four instructions).
python -m pc.run --steps 100 --batch-size 2

# Or record one Git commit per instruction.
python -m pc.run --steps 4 --batch-size 1 --trace

```

To demonstrate floppy boot, guest loading of the kernel sector, protected-mode handoff, and IA-32 execution:
```bash
python -m pc.run --init-boot-demo
python -m pc.run --steps 100 --batch-size 100
python -m pc.run_ia32 --steps 6 --batch-size 6
```

To replace the demo floppy with a bootable 1.44 MiB raw floppy image, initialize the BIOS state and import the image in separate commands:
```bash
python -m pc.run --init-boot-demo
python -m pc.run --import-floppy C:\path\to\freedos.img
python -m pc.run --steps 20 --batch-size 1 --trace
```
The imported image is stored as `pc-floppy.img` on `origin/hw-bus`. The importer checks the image size and boot signature; current BIOS/device support is limited, so this does not guarantee that FreeDOS boots. Trace mode requires `--batch-size 1` and creates one Git commit per instruction. See the [usage guide](docs/usage.md) for details.

Run the local-remote end-to-end integration test and existing tests with:
```bash
python -m unittest discover -s tests -v
```

Run the standalone C CPU tests with:
```bash
gcc -std=c11 -Wall -Wextra -Werror pc/x86_cpu.c tests/x86_cpu_test.c -o x86_cpu_test
./x86_cpu_test
```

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

