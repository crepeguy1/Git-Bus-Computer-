# Git-RAM Usage Guide

This guide covers the current Git-backed 8-bit computer, its sprite demos, the browser monitor, and the experimental x86 prototype. Commands are written for Windows PowerShell and should be run from the repository root unless stated otherwise.

## What the project does

The `hw-bus` Git branch is the shared hardware bus. The original machine stores its CPU, RAM, display, disk, and input state in `cpu.bin`, `ram.bin`, `vram.bin`, `disk.bin`, and `io.bin`. The CPU process commits machine updates to the bus; the keyboard process writes key presses; and the browser reads the display state.

The x86 experiment stores its 16-bit CPU, RAM, and floppy on `hw-bus`; its boot demo can hand off through a small GDT/CR0.PE transition to the separate 32-bit core. The 32-bit core then uses `ia32-cpu.bin` and sparse 128 MiB RAM pages. This demonstrates one boot path, not a complete BIOS, PC, or operating system; neither path can currently run PC games. See [the hardware specification](spec.md).

## Requirements

- Git, configured with a remote named `origin` and write access to the repository's `hw-bus` branch.
- Python 3.10 or later.
- Rust and Cargo.
- A C compiler. On Windows, the Rust `cc` build dependency may need Visual Studio Build Tools with the **Desktop development with C++** workload, MSVC linker (`link.exe`), and Windows SDK.
- A browser with internet access to read public files from `raw.githubusercontent.com`.

The first Git operation may open Git Credential Manager. Select the GitHub account that has write access to this repository. Do not enter credentials into the source files or command line.

## Run the interactive sprite demo

### One-command Windows setup

From File Explorer, double-click `start_git_ram.bat`, or run it from PowerShell:

```powershell
.\start_git_ram.bat
```

The script asks for confirmation because power-on erases the current hardware images and disk contents on `origin/hw-bus`. After confirmation it powers on the bus, flashes `move_sprite.asm`, opens separate CPU, keyboard, and web-server terminals, and opens the GPU page with live updates enabled. Focus the keyboard terminal and press **W/A/S/D**. Stop each component with **Ctrl+C** in its own terminal. If a step fails, the script stops before opening the remaining components; any bus writes already completed remain committed.

### Manual setup

### 1. Stop other bus writers

Stop any running CPU, keyboard, raycaster, or DMA processes with **Ctrl+C** before resetting or flashing the machine. Only one CPU should run against this bus at a time.

### 2. Power on the bus

From the repository root:

```powershell
python tools\power_on.py
```

**This resets all five original hardware images** on `origin/hw-bus`, including the disk and framebuffer. It also erases any program currently in RAM. Use it for a fresh start, not as a routine refresh.

### 3. Assemble and flash the movement program

```powershell
python tools\asm.py programs\move_sprite.asm --flash
```

This compiles the assembly program and writes it to `ram.bin` at `0x0200`, then resets the original CPU's program counter and run status. The program draws a sprite and waits for input.

For a one-time static image instead, flash `programs\hello_sprite.asm`.

### 4. Start the CPU

Open a terminal at the repository root and change into `bus` before running Cargo. The Rust bus resolves the repository root relative to this working directory.

```powershell
Set-Location .\bus
cargo run -- --batch-cycles 64
```

This fetches the latest `hw-bus` state and commits one snapshot per batch of 64 instructions. Use `--batch-cycles 1` for one commit per instruction; this creates many more remote Git operations. Keep this terminal open while the CPU is running.

### 5. Start the keyboard

Open another PowerShell terminal at the repository root:

```powershell
python io\keyboard.py
```

Focus this terminal and press **W**, **A**, **S**, or **D**. The controller sends one key event per press; it does not provide key-repeat while a key is held. Press **Q** to stop the keyboard controller.

## Run a computational program

`programs/fibonacci.asm` is a non-graphics test of the custom computer. It loops through ten iterations, performs 8-bit arithmetic, and stores the first ten Fibonacci numbers into RAM at `0x0300` through `0x0309`.

Stop the CPU if it is already running. If the `hw-bus` hardware has not been initialized, power it on first from the repository root:

```powershell
python tools\power_on.py
```

Power-on resets all five original hardware images and erases the virtual disk. Then, from the repository root, assemble and flash the program:

```powershell
python tools\asm.py programs\fibonacci.asm --flash
```

In a terminal whose working directory is `bus`, run the CPU:

```powershell
cargo run -- --batch-cycles 64
```

When it halts, read the results from the Git-backed RAM image:

```powershell
python -c "from tools.bus import GitMotherboard; ram = GitMotherboard().read_chip('ram.bin'); print(list(ram[0x300:0x30A]))"
```

Expected output:

```text
[0, 1, 1, 2, 3, 5, 8, 13, 21, 34]
```

This proves the assembler, CPU control flow and arithmetic, indirect memory writes, and Git-backed RAM work together for a complete program. It is still a small 8-bit custom computer; it does not run binaries built for PC operating systems.

### 6. Open the GPU monitor

Open a third terminal at the repository root and serve the GPU files:

```powershell
python -m http.server 5500 --directory gpu
```

Then open `http://localhost:5500` in a browser. Click **LIVE** to poll the latest `vram.bin` and `cpu.bin` from the public `hw-bus` branch. Keep the CPU and keyboard running. Stop the web server with **Ctrl+C**.

The browser fetches public raw files from GitHub; the local web server only hosts the page. A GitHub API rate limit can prevent commit-history browsing while live branch display continues to work. If the screen appears stale, hard-refresh with **Ctrl+F5**, then toggle **LIVE** off and on.

Selecting a historical frame with the slider, **Prev/Next**, or a history entry pauses LIVE so the selected frame stays on screen. Click **LIVE** again to return to the current branch state.

## Run the raycaster demo

The raycaster is a separate Python program that writes the 64×32 framebuffer directly. Do **not** run the original CPU at the same time because both would write `vram.bin`.

With the bus initialized and no other CPU or raycaster running, open separate terminals at the repository root:

```powershell
python io\keyboard.py
python tools\doom.py
```

Use the keyboard terminal for **W/S** to move and **A/D** to turn. View its output using the GPU monitor steps above. The original Doom executable is not supported.

## Experimental x86 PC prototype

This separate prototype stores `pc-cpu.bin`, `pc-ram.bin`, and `pc-floppy.img` on `hw-bus`, with sparse 4 KiB hard-disk pages under `pc/disk/`. Its instruction set is intentionally small; it has a minimal reset stub, limited INT 13h disk reads, and INT 10h page-0 teletype output, not a complete firmware/BIOS or operating system.

The following commands **write commits to `origin/hw-bus`** and initialize/reset the x86 demo images:

```powershell
python -m pc.run --init-demo
python -m pc.run --steps 100 --batch-size 2
```

Use `--batch-size 1 --trace` to commit and print each instruction separately. Do not run this prototype at the same time as another process that modifies the same bus state.

### Import a bootable floppy image

The x86 prototype can store a raw, bootable 1.44 MiB floppy image in `pc-floppy.img` on `origin/hw-bus`. Initialize the prototype BIOS state first, then import the image; importing replaces the floppy chip but leaves CPU and RAM state unchanged:

```powershell
python -m pc.run --init-boot-demo
python -m pc.run --import-floppy C:\path\to\freedos.img
python -m pc.run --steps 20 --batch-size 1 --trace
```

The importer requires exactly 1,474,560 bytes and the standard `0x55AA` boot-sector signature. It does not download or bundle an operating system. The current BIOS supports limited CHS disk reads and page-0 text teletype output; importing an image does not imply that FreeDOS will boot. Trace the first unsupported instruction or BIOS request to guide subsequent emulator work. Do not import or run an image while another process is modifying the same bus.

### Open the native x86 PC display

The x86 BIOS has a minimal text-mode teletype service (`INT 10h`, `AH=0Eh`) that writes to the guest's 80×25 text buffer at `B8000`. Start the display in another terminal:

```powershell
python -m pc.display --repo . --branch hw-bus
```

This opens a native desktop window and reads the locally tracked `origin/hw-bus` PC RAM every two seconds. Run the PC emulator in a separate terminal; its pushes update that local ref and display changes appear after each committed batch. The viewer does not fetch independently, avoiding competing Git operations while the emulator is pushing; run `git fetch origin hw-bus` to pick up changes made by another checkout. This is a text-mode viewer, not a general VGA adapter or 3D GPU.

On Windows, [`start_pc_text_display.bat`](../start_pc_text_display.bat) automates a fresh text-display demo: it prompts before replacing PC CPU/RAM/floppy state and the demo kernel sector on `origin/hw-bus`, imports the local `other-files\144m\x86BOOT.img`, opens the display window, and runs 12,000 instructions. Stop any other emulator or process writing to `origin/hw-bus` before setup; the bus retries Git non-fast-forward conflicts, but a continuously changing branch can still prevent a push. Earlier Git commits are not rolled back if a later setup step fails. The current boot probe demonstrates text output only; it does not boot DOS or Windows.

### Boot a kernel from the Git-backed hard disk

This demonstration initializes a BIOS-like reset stub, a 1.44 MiB Git-backed floppy image, a boot sector, a second-stage loader, and a tiny protected-mode kernel in the sparse Git-backed hard disk. The boot sector reads floppy sector 2 to `0x7C00`; the second stage reads floppy sector 2 to `0x7E00`, then issues an `INT 13h, AH=02h` read for hard-disk drive `0x80`, CHS `0/0/2` (LBA 1). The Python runner services that guest request by reading the corresponding 512 bytes from sparse disk page 0, resumes the guest, and the loader places the kernel at `0x8000`. The second stage loads a GDT, sets `CR0.PE`, and far-jumps to the kernel. The runner atomically hands off CPU and RAM state to the IA-32 core; this is a narrow boot path, not a unified CPU or PC implementation. Initialization resets the x86 demo images and writes to `origin/hw-bus`:

```powershell
python -m pc.run --init-boot-demo
python -m pc.run --steps 100 --batch-size 100
python -m pc.run_ia32 --steps 6 --batch-size 6
```

The 16-bit runner stops at the protected-mode handoff (38 instructions in this demo). Real-mode software interrupts dispatch through the IVT; `PUSHF`, `POPF`, and `IRET` support the interrupt frame. The demo BIOS handler at `F000:0100` invokes the emulator's private `INT F1` disk-service trap and returns with `IRET`. It supports CHS reads from floppy drive 0 and hard-disk drive `0x80`; unsupported requests set the carry flag and an error code. Hard-disk geometry is 255 heads × 63 sectors per track. This is a minimal BIOS path, not general BIOS or PC compatibility. The IA-32 core resumes at the kernel entry loaded from the sparse Git-backed hard disk; it halts with `EAX=0xC0DEF00D` and writes that marker at RAM address `0x300`. For instruction-by-instruction real-mode traces, use `python -m pc.run --steps 100 --batch-size 1 --trace`.

## Run the 32-bit Git-bus CPU test

This is a separate flat-address CPU subset, not a bootable PC or a Halo launcher. It writes only the `ia32-cpu.bin` state and RAM pages under `pc/` on `origin/hw-bus`; it does not reset the original 8-bit hardware chips. The CPU and modified RAM pages are committed atomically. Use a test remote first if you do not want to change your configured hardware branch:

```powershell
python -m pc.run_ia32 --init-demo
python -m pc.run_ia32 --steps 6 --batch-size 6 --trace
```

The demo uses ModR/M register and memory addressing, then writes and reads back `78 56 34 12` at guest RAM address `0x1000` before halting. To read it back from the bus:

```powershell
python -c "from pc.hardware_profile import RAM_CAPACITY_BYTES; from pc.sparse_device import GitSparseDevice; from tools.bus import GitMotherboard; print(GitSparseDevice(GitMotherboard(), 'ram', RAM_CAPACITY_BYTES).read(0x1000, 4).hex(' '))"
```

Expected output: `78 56 34 12`. Each batch temporarily materializes the guest's 128 MiB RAM image locally; only changed 4 KiB pages are added to Git.

### Run the protected-mode Fibonacci workload

This second IA-32 demo enters 32-bit protected mode, writes ten Fibonacci values as 32-bit integers at RAM address `0x0300`, and halts. It is separate from `programs/fibonacci.asm`, which targets the original custom 8-bit CPU. Initialization and execution write commits to `origin/hw-bus`:

```powershell
python -m pc.run_ia32 --init-protected-fibonacci
python -m pc.run_ia32 --steps 102 --batch-size 102 --trace
python -c "import struct; from pc.hardware_profile import RAM_CAPACITY_BYTES; from pc.sparse_device import GitSparseDevice; from tools.bus import GitMotherboard; data=GitSparseDevice(GitMotherboard(), 'ram', RAM_CAPACITY_BYTES).read(0x300, 40); print(struct.unpack('<10I', data))"
```

Expected values: `(0, 1, 1, 2, 3, 5, 8, 13, 21, 34)`. This is a small CPU/bus validation workload, not an operating-system or commercial-game loader.

### Load a raw 32-bit flat binary

The runner can load a local raw binary, initialize the CPU entry point, and commit both to the Git bus. The entry address must lie within the loaded bytes. This format has no executable headers, relocations, or operating-system support; Windows `.exe`/PE files (including Halo) are rejected. Unmodified RAM pages are preserved, so use a separate test branch if existing bus memory matters.

```powershell
python -m pc.run_ia32 --load-raw programs\my-program.bin --load-address 0x1000 --entry 0x1000
python -m pc.run_ia32 --steps 100 --batch-size 100 --trace
```

These commands write to `origin/hw-bus` unless `--repo` and `--branch` point to a separate test bus. The loader only supports raw 32-bit code using instructions implemented by this experimental CPU; it is not a general executable loader or a way to run Halo.

### Host-loader kernel smoke test (not a boot path)

The separate IA-32-only smoke test stores a 512-byte image in the sparse Git-backed disk. Python stages it into RAM and sets the entry point directly. This checks disk persistence and the IA-32 instructions but bypasses guest boot; use the floppy boot demo above for the guest-driven disk-read path.

```powershell
python -m pc.run_ia32 --init-kernel-demo
python -m pc.run_ia32 --boot-kernel-demo --steps 10 --batch-size 10 --trace
python -c "from pc.hardware_profile import RAM_CAPACITY_BYTES; from pc.sparse_device import GitSparseDevice; from tools.bus import GitMotherboard; print(GitSparseDevice(GitMotherboard(), 'ram', RAM_CAPACITY_BYTES).read(0x300, 4).hex(' '))"
```

Expected output: `0d f0 de c0`. These commands write to `origin/hw-bus` unless `--repo` and `--branch` point to a disposable test bus. This proves a kernel image can be persisted on Git-backed storage, loaded, and executed by the current subset; it does not boot an operating system or run Halo.

## Tests

From the repository root:

```powershell
python -m unittest discover -s tests -v
$testExe = Join-Path $env:TEMP "git-ram-x86-tests.exe"
gcc -std=c11 -Wall -Wextra -Werror pc\x86_cpu.c tests\x86_cpu_test.c -o $testExe
if ($LASTEXITCODE -eq 0) { & $testExe }
Remove-Item $testExe -ErrorAction SilentlyContinue
$ia32TestExe = Join-Path $env:TEMP "git-ram-ia32-tests.exe"
gcc -std=c11 -Wall -Wextra -Werror pc\ia32_cpu.c tests\ia32_cpu_test.c -o $ia32TestExe
if ($LASTEXITCODE -eq 0) { & $ia32TestExe }
Remove-Item $ia32TestExe -ErrorAction SilentlyContinue
```

The Python integration tests use a temporary local bare Git remote; they do not push test data to GitHub.

## Troubleshooting

- **A GitHub account selector appears:** choose the signed-in account that has write access to this repository and continue. Authentication is needed because hardware updates are pushed to `origin`.
- **Cargo says `link.exe` is missing:** install Visual Studio Build Tools with the C++ desktop workload and Windows SDK, then open a fresh terminal and rerun the Cargo command.
- **The CPU keeps printing only NOP:** it is executing blank or unflashed RAM. Stop the CPU, flash a program, then start the CPU again.
- **Keyboard presses have no effect:** check that the keyboard controller is running, its terminal has focus, and the CPU terminal is advancing cycles. Confirm that the program in RAM is `move_sprite.asm`.
- **The screen is blank or stale:** make sure the GPU page is showing the same repository and `hw-bus` branch, click **LIVE**, and hard-refresh with **Ctrl+F5**. The framebuffer must be nonzero for visible pixels.
- **Do not run `power_on.py` to fix a display refresh:** it resets the hardware images. Use the GPU's **LIVE** control instead.
