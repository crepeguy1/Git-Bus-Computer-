# Project Roadmap: The Git-Bus Computer 🖥️🔌

> Building a fully emulated, multi-chip virtual computer where **Git is the motherboard bus**—connecting a C/Rust CPU, Go DMA storage controller, Python assembler/keyboard, and a live HTML5 Canvas GPU across standard `.bin` hardware images.

---

## Architecture Overview

Every hardware chip runs as an independent process (in the language best suited for its role) and communicates exclusively via atomic commits and pulls on an orphan `hw-bus` Git branch.

```text
                  ┌──────────────────────────────────────────────┐
                  │           GIT REPO (MOTHERBOARD BUS)         │
                  │               branch: hw-bus                 │
                  │                                              │
                  │  ├── cpu.bin   (16 B)   Registers & Flags    │
                  │  ├── ram.bin   (4 KB)   System Memory        │
                  │  ├── vram.bin  (256 B)  64x32 Framebuffer    │
                  │  ├── disk.bin  (64 KB)  128x512B Block Disk  │
                  │  └── io.bin    (16 B)   Keyboard & DMA MMIO  │
                  └───▲────────▲────────▲────────▲────────▲──────┘
                      │        │        │        │        │
         ┌────────────┘        │        │        │        └────────────┐
         │                     │        │        │                     │
  ┌──────┴──────┐       ┌──────┴─────┐ ┌┴───────┐ ┌──────┴─────┐ ┌─────┴──────┐
  │  CPU Core   │       │  RAM Chip  │ │  GPU   │ │ Disk / DMA │ │ Keyboard & │
  │  (C / Rust) │       │  (Git-Bus) │ │(Web/JS)│ │    (Go)    │ │ Assembler  │
  └─────────────┘       └────────────┘ └────────┘ └────────────┘ │  (Python)  │
                                                                 └────────────┘
```

---

## Phase 1: Hardware Specification & Bus Driver (`Rust` / `Go`)
**Goal:** Define the binary ABI shared by all languages and replace slow CLI `git` subprocess calls with an in-process `libgit2` bus driver.

- [ ] **1.1 Hardware ABI (`SPEC.md`)**
  - Define exact byte offsets, endianness (Little-Endian), and struct layouts for `cpu.bin`, `ram.bin`, `vram.bin`, `disk.bin`, and `io.bin`.
  - Document the Instruction Set Architecture (ISA): 16-bit opcodes (`LOAD`, `STORE`, `ADD`, `SUB`, `JMP`, `JZ`, `DRAW`, `DMA_READ`, `HALT`).
- [ ] **1.2 Native Git-Bus Library (`bus-driver/`)**
  - Implement atomic multi-file tree commits (`cpu.bin` + `ram.bin` + `vram.bin` in a single commit per clock cycle) using Rust (`git2`) or Go (`go-git`).
  - Add **optimistic concurrency retry**: if another chip (e.g., Keyboard or Disk) pushes during a cycle, fetch the new `HEAD`, rebase the chip's target `.bin` file onto the updated tree, and retry push automatically.
- [ ] **1.3 Bus Initializer (`make power-on`)**
  - Script/command to initialize or reset the orphan `hw-bus` branch with zeroed hardware `.bin` files.

---

## Phase 2: Assembler & Keyboard I/O (`Python`)
**Goal:** Make it easy to write programs for the machine and send live hardware interrupts over Git.

- [ ] **2.1 Custom Assembler (`tools/asm.py`)**
  - Compile human-readable assembly (`.asm`) with labels and data directives into raw machine bytecode.
  - Flash compiled ROMs directly into `ram.bin` (`0x0200`) or boot sectors on `disk.bin` via the Git bus.
- [ ] **2.2 Keyboard Interrupt Controller (`io/keyboard.py`)**
  - Capture terminal keypresses (`WASD`, `Space`, `Enter`) and push scancodes into `io.bin` (`[KEY_CODE, KEY_DOWN]`) on `hw-bus`.
  - Add a **GitHub Web Input** option: allow visitors to trigger keypresses via a GitHub Actions workflow dispatch.

---

## Phase 3: The CPU Core (`C` or `Rust`)
**Goal:** Build a deterministic fetch-decode-execute processor that persists its state on the Git bus.

- [ ] **3.1 Register & ALU Engine (`cpu/`)**
  - Implement 8 general-purpose registers (`R0`–`R7`), Program Counter (`PC`), Stack Pointer (`SP`), Accumulator (`ACC`), and Zero/Carry flags.
  - Read `cpu.bin`, `ram.bin`, and `io.bin` from the bus; write updated `cpu.bin` and `ram.bin` back on each clock cycle.
- [ ] **3.2 Clock Batching & Turbo Mode**
  - Support `1-cycle = 1-commit` mode (for step-by-step `git log` inspection) and `N-cycles = 1-commit` frame-batched mode (for playable ~1–2 FPS graphics).
- [ ] **3.3 Sprite & Framebuffer Instructions (`DRAW`)**
  - Implement XOR sprite blitting into `vram.bin` (CHIP-8 style) with collision detection (`VF` flag).

---

## Phase 4: Block Storage & DMA Controller (`Go`)
**Goal:** Emulate a persistent hard drive (`disk.bin`) that transfers data into RAM without CPU intervention.

- [ ] **4.1 Storage Daemon (`disk/dma_controller.go`)**
  - Poll `origin/hw-bus` for changes to `io.bin` DMA registers (`DMA_CMD`, `DMA_SECTOR`, `DMA_RAM_ADDR`).
  - On `DMA_READ` (`0x01`): read 512-byte sector `N` from `disk.bin`, write it into `ram.bin` at `DMA_RAM_ADDR`, set `DMA_STATUS = DONE`, and push the updated tree.
  - On `DMA_WRITE` (`0x02`): copy 512 bytes from `ram.bin` into `disk.bin` sector `N`.
- [ ] **4.2 Bootloader Support**
  - Load Sector `0` of `disk.bin` into `ram.bin` at power-on so the CPU can boot an OS/program directly from the virtual hard drive.

---

## Phase 5: Live Web GPU & Time-Travel Debugger (`TypeScript` / `HTML5`)
**Goal:** Turn `vram.bin` into a live monitor anyone can view in their browser—plus a visual hardware debugger.

- [ ] **5.1 Browser GPU Monitor (`gpu/index.html`)**
  - Fetch `vram.bin` directly from `https://githubusercontent.com<user>/<repo>/hw-bus/vram.bin` (or local dev server) and render the 64×32 monochrome framebuffer on an HTML5 `<canvas>` with CRT scanline styling.
  - Host via **GitHub Pages** so anyone visiting the repository sees the live screen output.
- [ ] **5.2 Git History "Time-Travel" Scrubber**
  - Use the GitHub Commits API in the web GPU to let visitors scrub backward and forward through `hw-bus` commit SHAs—replaying every frame and inspecting CPU register states (`cpu.bin`) at any point in history.

---

## Phase 6: Showcase Demos & Benchmarks
**Goal:** Prove the entire multi-language hardware stack works end-to-end.

- [ ] **6.1 Demo 1 — Bootloader & Disk Read:** Boot from `disk.bin` sector 0, load a string from sector 1 into `ram.bin`, and render it to `vram.bin`.
- [ ] **6.2 Demo 2 — Interactive Bouncing Pixel / Pong:** Run the C/Rust CPU, Go Disk daemon, Python keyboard controller, and Browser GPU simultaneously across separate terminals/machines.
- [ ] **6.3 Benchmarks & Post-Mortem:** Measure effective clock speed (Hz), total commits generated, packfile size, and lessons learned from abusing Git as a system bus.
