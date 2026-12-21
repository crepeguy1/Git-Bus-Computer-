"""Poll the Git-backed I/O registers and service sector-sized disk DMA requests."""

import os
import struct
import sys
import time

# Allow importing GitMotherboard from ../tools
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))
from tools.bus import GitMotherboard

SECTOR_SIZE = 512
MAX_SECTORS = 128

DMA_CMD_IDLE = 0x00
DMA_CMD_READ = 0x01
DMA_CMD_WRITE = 0x02

DMA_STATUS_READY = 0x00
DMA_STATUS_BUSY = 0x01
DMA_STATUS_DONE = 0x02
DMA_STATUS_ERR = 0xEE


def main() -> None:
    repo_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    mb = GitMotherboard(repo_dir=repo_dir, branch="hw-bus")
    transfer_count = 0

    print("💾 DMA Storage Controller online. Watching origin/hw-bus for DMA interrupts...")

    while True:
        try:
            io_buf = mb.read_chip("io.bin", fetch_first=True)
        except Exception as exc:
            print(f"Fetch warning: {exc}")
            time.sleep(2.0)
            continue

        dma_cmd = io_buf[0x02]
        dma_sector = io_buf[0x03]
        dma_ram_addr = struct.unpack_from("<H", io_buf, 0x04)[0]
        dma_status = io_buf[0x06]

        if dma_status != DMA_STATUS_BUSY:
            time.sleep(1.5)
            continue

        transfer_count += 1
        print(
            f"[DMA #{transfer_count:04d}] Interrupt: cmd=0x{dma_cmd:02X} "
            f"sector={dma_sector} ram_addr=0x{dma_ram_addr:04X}"
        )

        # Reject requests that would run past either the 128-sector disk or 4 KiB RAM.
        if dma_sector >= MAX_SECTORS or dma_ram_addr + SECTOR_SIZE > 4096:
            io_buf[0x02] = DMA_CMD_IDLE
            io_buf[0x06] = DMA_STATUS_ERR
            msg = f"[DISK #{transfer_count:04d}] DMA_ERR sec={dma_sector} addr=0x{dma_ram_addr:04X} -> io.bin"
            sha = mb.commit_chips({"io.bin": bytes(io_buf)}, msg)
            print(f"  -> {msg} [{sha[:7]}]")
            continue

        disk_buf = mb.read_chip("disk.bin", fetch_first=False)
        ram_buf = mb.read_chip("ram.bin", fetch_first=False)

        disk_off = dma_sector * SECTOR_SIZE
        ram_off = dma_ram_addr

        if dma_cmd == DMA_CMD_READ:
            ram_buf[ram_off : ram_off + SECTOR_SIZE] = disk_buf[disk_off : disk_off + SECTOR_SIZE]
            io_buf[0x02] = DMA_CMD_IDLE
            io_buf[0x06] = DMA_STATUS_DONE
            msg = f"[DISK #{transfer_count:04d}] DMA_READ sec=0x{dma_sector:02X} -> ram.bin@0x{dma_ram_addr:04X}, io.bin"
            sha = mb.commit_chips({"ram.bin": bytes(ram_buf), "io.bin": bytes(io_buf)}, msg)
            print(f"  -> {msg} [{sha[:7]}]")

        elif dma_cmd == DMA_CMD_WRITE:
            disk_buf[disk_off : disk_off + SECTOR_SIZE] = ram_buf[ram_off : ram_off + SECTOR_SIZE]
            io_buf[0x02] = DMA_CMD_IDLE
            io_buf[0x06] = DMA_STATUS_DONE
            msg = f"[DISK #{transfer_count:04d}] DMA_WRITE sec=0x{dma_sector:02X} <- ram.bin@0x{dma_ram_addr:04X}, io.bin"
            sha = mb.commit_chips({"disk.bin": bytes(disk_buf), "io.bin": bytes(io_buf)}, msg)
            print(f"  -> {msg} [{sha[:7]}]")

        else:
            io_buf[0x02] = DMA_CMD_IDLE
            io_buf[0x06] = DMA_STATUS_ERR
            msg = f"[DISK #{transfer_count:04d}] DMA_UNKNOWN_CMD 0x{dma_cmd:02X} -> io.bin"
            mb.commit_chips({"io.bin": bytes(io_buf)}, msg)


if __name__ == "__main__":
    main()
