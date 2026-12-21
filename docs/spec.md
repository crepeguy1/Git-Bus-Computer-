# Hardware Specification (`SPEC.md`) — Git-Bus Computer v1.0

> **Endianness:** All multi-byte integers (`u16`) are **Little-Endian**.  
> **Bus Transport:** Orphan Git branch `hw-bus` containing five fixed-size binary files.  
> **Atomicity Rule:** A hardware device may modify one or more `.bin` files in a single Git tree commit, provided it only writes to fields it owns per the ownership rules below.

---

## 1. Hardware Bus Files (`hw-bus` Branch)

| File | Size (Bytes) | Primary Writer(s) | Readers | Description |
| :--- | :---: | :--- | :--- | :--- |
| `cpu.bin` | `16` | CPU | Web GPU, Debugger | CPU registers, program counter, flags, cycle counter |
| `ram.bin` | `4096` | CPU, Disk DMA | CPU, Disk DMA | 4 KB main system memory (BIOS, stack, code, heap) |
| `vram.bin` | `256` | CPU (`DRAW` / `CLS`) | Web GPU | 64 × 32 monochrome pixel framebuffer (1 bit/pixel) |
| `disk.bin` | `65536` | Disk Controller | Disk Controller | 64 KB persistent block storage (128 sectors × 512 B) |
| `io.bin` | `16` | Keyboard, CPU, Disk | CPU, Keyboard, Disk | Memory-Mapped I/O (keyboard scancodes + DMA control) |

---

## 2. Binary Struct Layouts

### 2.1 `cpu.bin` (16 Bytes)
```text
Offset  Size  Type   Field     Description
──────  ────  ─────  ────────  ──────────────────────────────────────────
0x00    2     u16    PC        Program Counter (defaults to 0x0200)
0x02    2     u16    SP        Stack Pointer (grows down from 0x01FF)
0x04    1     u8     FLAGS     Bit 0: ZERO (Z) | Bit 1: CARRY/COLLISION (C)
0x05    1     u8     STATUS    0x00 = RUNNING | 0x01 = HALTED | 0xFF = FAULT
0x06    8     u8[8]  R0..R7    General-purpose 8-bit registers
0x0E    2     u16    CYCLES    Total instructions executed (wraps at 65535)
```

### 2.2 `ram.bin` (4,096 Bytes / `0x0000` – `0x0FFF`)
```text
Address Range     Size     Region         Description
────────────────  ───────  ─────────────  ───────────────────────────────
0x0000 – 0x00FF   256 B    BIOS / Font    Built-in 4x5 hex font sprites
0x0100 – 0x01FF   256 B    Call Stack     Return addresses (16-bit entries)
0x0200 – 0x0DFF   3,072 B  Program / RAM  Executable bytecode & variables
0x0E00 – 0x0FFF   512 B    DMA Buffer     Default sector staging area
```

### 2.3 `vram.bin` (256 Bytes)
* **Resolution:** `64` pixels wide × `32` pixels high = `2,048` pixels (`256` bytes).
* **Layout:** Row-major order. Each row is `8` bytes (`64` bits).
* **Bit Order:** MSB (`bit 7`) is the leftmost pixel of each 8-pixel byte; LSB (`bit 0`) is the rightmost pixel.
  ```text
  byte_index = (y * 8) + (x // 8)
  bit_mask   = 0x80 >> (x % 8)
  pixel_on   = (vram[byte_index] & bit_mask) != 0
  ```

### 2.4 `disk.bin` (65,536 Bytes)
* **Geometry:** `128` sectors (`0x00` – `0x7F`), each `512` bytes (`0x0200`).
* **Offset Formula:** `disk_byte_offset = sector_id * 512`.
* **Boot Convention:** Sector `0x00` holds the boot image; Sector `0x01+` holds user data/assets.

### 2.5 `io.bin` (16 Bytes)
```text
Offset  Size  Type  Field         Owner(s)       Description
──────  ────  ────  ────────────  ─────────────  ────────────────────────────────────
0x00    1     u8    KEY_CODE      Keyboard       ASCII or scancode (0x00 = none)
0x01    1     u8    KEY_STATE     Keyboard/CPU   0x00 = idle | 0x01 = pressed (CPU clears after read)
0x02    1     u8    DMA_CMD       CPU / Disk     0x00 = IDLE | 0x01 = READ_SECTOR | 0x02 = WRITE_SECTOR
0x03    1     u8    DMA_SECTOR    CPU            Target disk sector (0x00 – 0x7F)
0x04    2     u16   DMA_RAM_ADDR  CPU            Target address in ram.bin (must be <= 0x0E00)
0x06    1     u8    DMA_STATUS    Disk           0x00 = READY | 0x01 = BUSY | 0x02 = DONE | 0xEE = ERR
0x07    9     u8[9] RESERVED      —              Reserved for future peripherals (zeroed)
```

---

## 3. DMA Handshake Protocol (CPU ↔ Go Disk Controller)

1. **CPU initiates transfer:**
   * Writes `DMA_SECTOR`, `DMA_RAM_ADDR`, and sets `DMA_CMD = 0x01` (Read) or `0x02` (Write) in `io.bin`.
   * Sets `DMA_STATUS = 0x01` (`BUSY`) and pushes `io.bin` to `hw-bus`.
2. **Disk Controller executes transfer:**
   * Detects `DMA_STATUS == 0x01` on `origin/hw-bus`.
   * Copies 512 bytes between `disk.bin[DMA_SECTOR * 512]` and `ram.bin[DMA_RAM_ADDR]`.
   * Sets `DMA_CMD = 0x00` (`IDLE`) and `DMA_STATUS = 0x02` (`DONE`).
   * Atomically pushes updated `ram.bin` (or `disk.bin`) + `io.bin` in **one commit**.
3. **CPU resumes:**
   * Polls `io.bin` until `DMA_STATUS == 0x02`, resets `DMA_STATUS = 0x00`, and continues execution.

---

## 4. Instruction Set Architecture (ISA)

All instructions are **fixed-width 32-bit (4 bytes)** for dead-simple decoding across C, Rust, and Python:

```text
Byte 0       Byte 1       Byte 2       Byte 3
[ OPCODE ]   [  ARG1  ]   [  ARG2  ]   [  ARG3  ]
```
*(When a 16-bit address or immediate `IMM16` is needed, `ARG2` = low byte and `ARG3` = high byte.)*

| Opcode | Mnemonic | Operands | Operation |
| :---: | :--- | :--- | :--- |
| `0x00` | `NOP` | `00 00 00` | No operation (`PC += 4`) |
| `0x01` | `HALT` | `00 00 00` | Set `cpu.STATUS = 0x01` and stop execution |
| `0x02` | `LDI` | `Rd, Imm8, 00` | `R[Rd] = Imm8` |
| `0x03` | `MOV` | `Rd, Rs, 00` | `R[Rd] = R[Rs]` |
| `0x04` | `LOAD` | `Rd, Addr16` | `R[Rd] = RAM[Addr16]` |
| `0x05` | `STORE` | `Rs, Addr16` | `RAM[Addr16] = R[Rs]` |
| `0x06` | `LOADR` | `Rd, Raddr_lo, Raddr_hi` | `addr = (R[Raddr_hi] << 8) \| R[Raddr_lo]`; `R[Rd] = RAM[addr]` |
| `0x07` | `STORER`| `Rs, Raddr_lo, Raddr_hi` | `addr = (R[Raddr_hi] << 8) \| R[Raddr_lo]`; `RAM[addr] = R[Rs]` |
| `0x10` | `ADD` | `Rd, Rs, 00` | `res = R[Rd] + R[Rs]`; `C = (res > 0xFF)`; `R[Rd] = res & 0xFF`; update `Z` |
| `0x11` | `SUB` | `Rd, Rs, 00` | `C = (R[Rd] >= R[Rs])`; `R[Rd] = (R[Rd] - R[Rs]) & 0xFF`; update `Z` |
| `0x12` | `XOR` | `Rd, Rs, 00` | `R[Rd] ^= R[Rs]`; update `Z` |
| `0x13` | `AND` | `Rd, Rs, 00` | `R[Rd] &= R[Rs]`; update `Z` |
| `0x20` | `JMP` | `00, Addr16` | `PC = Addr16` |
| `0x21` | `JZ` | `00, Addr16` | If `FLAGS.Z == 1`, `PC = Addr16` |
| `0x22` | `JNZ` | `00, Addr16` | If `FLAGS.Z == 0`, `PC = Addr16` |
| `0x23` | `CALL` | `00, Addr16` | Push `PC` to stack (`SP -= 2`), `PC = Addr16` |
| `0x24` | `RET` | `00 00 00` | Pop `PC` from stack (`SP += 2`) |
| `0x30` | `CLS` | `00 00 00` | Zero all 256 bytes of `vram.bin` |
| `0x31` | `DRAW` | `Rx, Ry, Height` | XOR `Height`-byte sprite from `RAM[(R7<<8)\|R6]` onto `vram.bin` at `(R[Rx], R[Ry])`; set `FLAGS.C = 1` on pixel collision |
| `0x40` | `INKEY` | `Rd, 00, 00` | Read `io.KEY_CODE` into `R[Rd]`; if `io.KEY_STATE == 1`, set `Z = 0` and clear `KEY_STATE`, else `Z = 1` |
| `0x50` | `DMAREAD`| `Rsec, Addr16` | Trigger `DMA_READ` of sector `R[Rsec]` into `RAM[Addr16]` |
| `0x51` | `DMAWRITE`| `Rsec, Addr16` | Trigger `DMA_WRITE` of `RAM[Addr16]` into sector `R[Rsec]` |

---

## 5. Commit Message Convention (Bus Trace Format)

All components format commit messages consistently so `git log hw-bus --oneline` reads like a hardware logic analyzer:

```text
[CPU  #0014] DRAW (10, 8) h=5 -> cpu.bin, vram.bin
[DISK #0002] DMA_READ sec=0x01 -> ram.bin@0x0E00, io.bin
[KBD  #0007] KEY_DOWN 0x57 ('W') -> io.bin
[ASM  #0001] FLASH rom (128B) -> ram.bin@0x0200
```

---

## 6. Experimental x86 PC Extension

The separate x86 experiment stores its state on the same `hw-bus` branch without changing the existing 8-bit `cpu.bin` / `ram.bin` ABI.

| File | Size | Description |
| :--- | :---: | :--- |
| `pc-cpu.bin` | 54 B | 40-byte legacy register/status prefix plus CR0, GDTR, and protected-mode handoff EIP |
| `pc-ram.bin` | 1 MiB | 20-bit real-mode address space; physical addresses wrap at 1 MiB |
| `pc-floppy.img` | 1.44 MiB | 80-cylinder, 2-head, 18-sector-per-track floppy image |

`pc/run.py` loads the CPU, RAM, and floppy images from `origin/hw-bus`, runs the C x86 core, and commits updated CPU and RAM images together. Disk reads are read-only; the boot disk itself remains in Git. `--batch-size 1` records each instruction as its own Git commit; larger values commit one machine snapshot per batch. Existing 40-byte `pc-cpu.bin` images are upgraded to 54 bytes when the Python runner loads them.

The `--init-boot-demo` path starts at the x86 reset vector, far-jumps to a small BIOS-like stub, loads floppy sector 1 to `0000:7C00`, then transfers control to it. Real-mode `INT imm8` dispatches through the IVT; the core implements `PUSHF`, `POPF`, and `IRET` for this interrupt path. The demo installs vector `0x13` at `F000:0100`; that guest-visible BIOS handler invokes a private `INT F1` disk-service trap, then returns with `IRET`. It also installs vector `0x10` at `F000:0120`; the minimal `AH=0Eh`, page-0 teletype handler invokes private `INT F0` and writes characters and attribute `0x07` into the 80×25 text buffer at physical `0xB8000`, with the cursor in the BIOS data area at `0x450`. The separate native display window reads this text buffer from Git-backed `pc-ram.bin`; it is a text viewer, not a graphics accelerator. The boot sector requests floppy sector 2; the second-stage code requests floppy sector 2, then requests hard-disk drive `0x80`, CHS `0/0/2` (LBA 1). For the hard-disk request, the CPU yields with status `0x03`; Python reads the requested bytes through `GitSparseDevice` from `pc/disk/`, updates the interrupt return flags, and resumes execution. The guest loader places the kernel at `0000:8000`. Floppy geometry is 80 cylinders × 2 heads × 18 sectors per track; hard-disk reads use 255 heads × 63 sectors per track. Unsupported requests set `CF` and `AH` on failure. The second stage loads its GDT, sets CR0.PE, and far-jumps to the kernel. At that validated code-descriptor jump, the runner atomically stores the 16-bit CPU snapshot, 32-bit `ia32-cpu.bin` state, `pc-ram.bin`, and corresponding sparse IA-32 RAM pages in one Git commit. `pc.run_ia32` then continues at the kernel entry point. BIOS disk and video operations are still host-assisted through private traps; this is not a complete BIOS or fully unified CPU.

The current 16-bit instruction subset includes ModR/M-based 8- and 16-bit `MOV` loads/stores, moves to/from supported segment registers, and `LEA`; `LES r16, m16:16` (`C4`); `XCHG r/m8, r8` (`86`) and `XCHG AX, r16` (`91`–`97`); `ADD`, `ADC`, `SUB`, `SBB`, `AND`, `OR`, `XOR`, `CMP`, and `TEST` across supported register and memory operands; unsigned byte/word `MUL` and `DIV`; 8-bit `ROR r/m8, 1` (`D0 /1`); 16-bit `SHR r/m16, 1` (`D1 /5`) and `SHR r/m16, CL` (`D3 /5`); byte accumulator-immediate operations, word accumulator-immediate `ADD`, `SUB`, and `CMP`, and the `80`/`81`/`83` immediate groups; 16-bit `INC`/`DEC`, `CBW`/`CWD`, `CLI`/`STI` (updating `FLAGS.IF`), `CLD`/`STD` (updating `FLAGS.DF`), general-register, segment-register, and memory stack operations, `LOOP`/`LOOPE`/`LOOPNE`/`JCXZ`, short conditional branches, near relative and register/memory `CALL` and `JMP`, memory-indirect far `JMP`, and near `RET`. `XCHG` does not change flags. `INC` and `DEC` update the arithmetic status flags other than carry. `MUL` sets carry and overflow when the upper half of the product is nonzero; the other architecturally undefined arithmetic flags are left unchanged. `DIV r/m8` divides `AX` by an 8-bit operand, placing the quotient in `AL` and remainder in `AH`; `DIV r/m16` divides `DX:AX` by a 16-bit operand, placing the quotient in `AX` and remainder in `DX`. Zero divisors and quotients exceeding the destination width fault; flags are left unchanged. `LES` reads a far pointer from memory and loads its offset into the selected general register and its segment into `ES`; a register source faults. `ROR r/m8, 1` updates carry and overflow; other flags are unchanged. `SHR` masks `CL` to five bits; a zero effective count leaves the operand and flags unchanged, and architecturally undefined flags are left unchanged. The implemented string instructions are `MOVS`, `CMPS`, `STOS`, `LODS`, and `SCAS` in byte and word forms, with `REP`, `REPE`, and `REPNE` behavior; each repeated iteration runs as one emulator step. `ES`, `CS`, `SS`, and `DS` segment-override prefixes are supported for memory operands and string sources, while string destinations use `ES`. Arithmetic updates carry, parity, auxiliary-carry, zero, sign, and overflow flags; logical operations clear carry, auxiliary-carry, and overflow and update parity, zero, and sign. Effective addresses support the 8086 base/index combinations, direct 16-bit addressing, signed 8-bit displacement, 16-bit displacement, and default `SS` selection for `BP`-based operands. This is a deliberately small starting subset, not a general 8086 implementation.

The 16-bit core still lacks a full real-mode instruction set, hardware interrupt delivery, PC peripherals, and an operating system. `CLI`/`STI` only clear/set the interrupt-enable flag; no hardware interrupt sources are delivered. The bridge only supports the demonstrated GDT-based ring-0 transition; it does not add paging, protected-mode interrupts/exceptions, privilege changes, or general BIOS support. Neither core can boot Windows or run commercial games.

`pc-cpu.bin` field offsets:

| Offset | Size | Field |
| :---: | :---: | :--- |
| `0x00`–`0x0F` | 16 B | `AX`, `CX`, `DX`, `BX`, `SP`, `BP`, `SI`, `DI` (`u16` each) |
| `0x10`–`0x17` | 8 B | `CS`, `DS`, `SS`, `ES` (`u16` each) |
| `0x18` | 2 B | `IP` |
| `0x1A` | 2 B | `FLAGS` |
| `0x1C` | 8 B | Instruction count |
| `0x24` | 1 B | Status: `0x00` running, `0x01` halted, `0x02` protected-mode handoff, `0x03` pending Git-backed disk read, `0xFF` fault |
| `0x25`–`0x27` | 3 B | Reserved, zero |
| `0x28` | 4 B | CR0 |
| `0x2C` | 4 B | GDTR base |
| `0x30` | 2 B | GDTR limit |
| `0x32` | 4 B | 32-bit handoff EIP |

## 7. Experimental Halo PC Minimum Hardware Profile

The target profile in `pc/hardware_profile.py` reflects the published minimum requirements for the 2003 Windows PC port of *Halo: Combat Evolved* (not the original Xbox build):

| Component | Minimum target |
| :--- | :--- |
| CPU | 32-bit x86, Pentium II or AMD Athlon equivalent |
| RAM | 128 MiB (`128 × 1024²` bytes) |
| GPU | 3D accelerator with hardware transform and lighting (T&L), 32 MiB VRAM |
| Graphics API | DirectX 8.1 |
| Disk | 1.2 GB (1,200,000,000 bytes) |
| Operating system | Windows 98 SE, ME, 2000, or XP |

Source: [Halopedia — Halo: Combat Evolved (PC port), system requirements](https://www.halopedia.org/Halo:_Combat_Evolved_(PC_port)#System_requirements).

`pc/sparse_device.py` provides Git-backed, 4 KiB sparse RAM and disk devices at the profile capacities. Pages are stored under `pc/ram/` and `pc/disk/`. Unwritten pages read as zero and are not materialized in Git. Dirty pages are committed together; the disk has a partial final page, and accesses beyond the exact byte capacity are rejected. The guest BIOS hook reads requested hard-disk sectors from this sparse device without materializing the full disk.

The 32-bit subset is run on the Git bus by `pc/run_ia32.py`. It expands sparse RAM to a temporary 128 MiB image for execution, then commits the updated CPU state and only changed 4 KiB RAM pages together. Implemented operations include immediate and ModR/M `MOV`, 32-bit `ADD`/`SUB`/`XOR`/`CMP`/`TEST`, `LEA`, immediate arithmetic groups, `INC`/`DEC`, `CWDE`/`CDQ`, `CLI`/`STI` (updating `EFLAGS.IF`), `CLD`/`STD` (updating `EFLAGS.DF`), stack operations, `CALL`/`RET`, short/near conditional jumps, `LGDT`, `MOV` to/from CR0, `MOV` to data segment registers, and immediate far jumps. A minimal protected-mode transition is supported: load a GDT, set CR0.PE, far-jump to a present 32-bit ring-0 code descriptor, and load ring-0 data/stack descriptors. Segment bases and limits are checked for instruction fetches, memory operands, and stack accesses.

This is not a complete protected-mode CPU. Only the GDT and ring 0 are supported; LDTs, privilege changes, 16-bit protected-mode segments, paging, hardware interrupt delivery/exceptions, IDT/TSS, BIOS, and operating-system boot are not implemented. `CLI`/`STI` only change `EFLAGS.IF`; they do not enable interrupt delivery. Enabling CR0.PG faults explicitly. The older `pc/x86_cpu.c` remains a separate 16-bit prototype; the original bus machine remains 8-bit with 4 KiB RAM and a 64 KiB disk. The T&L-capable GPU and DirectX compatibility are not implemented, and no Halo executable is being run.

The new 32-bit core's `ia32-cpu.bin` state format is 138 bytes. Its original 56-byte prefix retains eight little-endian 32-bit general registers, `EIP`, `EFLAGS`, instruction count, and status; the extension stores CR0, GDTR, and six 12-byte segment caches. Existing 56-byte CPU states are accepted and expanded with reset segment state on the first runner execution. This milestone enables a small protected-mode transition, but does not make the machine capable of booting an operating system.

The separate IA-32 kernel smoke test stores a 512-byte image in sector 1 of the sparse disk, then uses a host-side loader to stage it in RAM. It remains a test convenience and is not the guest boot path; the boot demo loads its kernel from the Git-backed hard disk using a guest-requested real-mode BIOS read.

Sparse capacity is not the same as free space: only allocated pages consume Git object storage, but filling the entire virtual disk would still mean storing 1.2 GB in Git, which may exceed ordinary GitHub repository limits or quotas.
