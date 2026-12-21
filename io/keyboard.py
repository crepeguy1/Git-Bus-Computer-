"""Translate local WASD key presses into Git-backed keyboard I/O registers."""

import os
import sys

# Allow importing GitMotherboard from ../tools
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))
from tools.bus import GitMotherboard

if os.name == "nt":
    import msvcrt

    def get_key() -> bytes:
        return msvcrt.getch()
else:
    import termios
    import tty

    def get_key() -> bytes:
        fd = sys.stdin.fileno()
        old = termios.tcgetattr(fd)
        try:
            tty.setraw(fd)
            return sys.stdin.read(1).encode()
        finally:
            termios.tcsetattr(fd, termios.TCSADRAIN, old)


def main() -> None:
    repo_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    mb = GitMotherboard(repo_dir=repo_dir, branch="hw-bus")
    key_count = 0

    print("  GitBus Keyboard Controller online!")
    print("Press W / A / S / D to send hardware key interrupts over Git (or Q to quit).\n")

    while True:
        raw = get_key()
        if not raw:
            continue

        # Handle arrow key escape prefixes on Windows
        if raw in (b"\x00", b"\xe0"):
            _ = get_key()
            continue

        ch = raw.decode(errors="ignore").upper()
        if ch == "Q":
            print("Keyboard controller powering off.")
            break

        if ch in ("W", "A", "S", "D"):
            scancode = ord(ch)
            key_count += 1
            io_buf = mb.read_chip("io.bin", fetch_first=True)
            # The guest polls byte 0 for the key and byte 1 for the pressed flag.
            io_buf[0x00] = scancode  # KEY_CODE
            io_buf[0x01] = 0x01      # KEY_STATE = pressed

            msg = f"[KBD  #{key_count:04d}] KEY_DOWN 0x{scancode:02X} ('{ch}') -> io.bin"
            sha = mb.commit_chips({"io.bin": bytes(io_buf)}, msg)
            print(f"{msg} [{sha[:7]}]")


if __name__ == "__main__":
    main()
