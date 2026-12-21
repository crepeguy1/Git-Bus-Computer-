"""Poll the committed VGA text buffer and render it in a native Tk window."""

import argparse
import os
import subprocess
import tkinter as tk

from pc.run import RAM_CHIP
from tools.bus import GitMotherboard

TEXT_VIDEO_ADDRESS = 0xB8000
TEXT_COLUMNS = 80
TEXT_ROWS = 25
TEXT_BYTES = TEXT_COLUMNS * TEXT_ROWS * 2
REFRESH_INTERVAL_MS = 2000


def decode_text_frame(memory: bytes) -> str:
    if len(memory) < TEXT_VIDEO_ADDRESS + TEXT_BYTES:
        raise ValueError("PC RAM image is too small to contain VGA text memory")

    rows = []
    for row in range(TEXT_ROWS):
        characters = []
        row_address = TEXT_VIDEO_ADDRESS + row * TEXT_COLUMNS * 2
        for column in range(TEXT_COLUMNS):
            # VGA text cells interleave a CP437 character byte and an attribute byte.
            character = memory[row_address + column * 2]
            if character < 0x20 or character == 0x7F:
                characters.append(" ")
            else:
                characters.append(bytes((character,)).decode("cp437"))
        rows.append("".join(characters))
    return "\n".join(rows)


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Show the Git-backed x86 PC text display in a native window."
    )
    parser.add_argument("--repo", default=".", help="Git checkout containing the bus remote")
    parser.add_argument("--branch", default="hw-bus", help="Git bus branch")
    args = parser.parse_args()

    motherboard = GitMotherboard(
        repo_dir=os.path.abspath(args.repo),
        branch=args.branch,
    )
    root = tk.Tk()
    root.title("Git-Bus PC Display (VGA text mode)")
    root.geometry("800x490")
    root.configure(background="#111111")

    screen = tk.Text(
        root,
        width=TEXT_COLUMNS,
        height=TEXT_ROWS,
        wrap="none",
        font=("Jetbrains Nerd Font Mono", 12),
        foreground="#00C91B",
        background="#050505",
        padx=12,
        pady=12,
        borderwidth=0,
        state="disabled",
    )
    screen.pack(fill="both", expand=True)
    status = tk.StringVar(value=f"Reading local origin/{args.branch}")
    tk.Label(
        root,
        textvariable=status,
        anchor="w",
        foreground="#AAAAAA",
        background="#111111",
        padx=8,
        pady=4,
    ).pack(fill="x")

    last_frame: list[str | None] = [None]

    def refresh() -> None:
        try:
            # The display reads the local fetched ref; it never writes guest memory.
            frame = decode_text_frame(
                bytes(motherboard.read_chip(RAM_CHIP, fetch_first=False))
            )
        except subprocess.CalledProcessError as exc:
            detail = exc.stderr.decode("utf-8", "replace").strip()
            status.set(f"Git read failed: {detail or exc}")
        except (OSError, ValueError) as exc:
            status.set(f"Display read failed: {exc}")
        else:
            if frame != last_frame[0]:
                screen.configure(state="normal")
                screen.delete("1.0", "end")
                screen.insert("1.0", frame)
                screen.configure(state="disabled")
                last_frame[0] = frame
            status.set(f"Showing {RAM_CHIP} from local origin/{args.branch}")
        root.after(REFRESH_INTERVAL_MS, refresh)

    root.after(0, refresh)
    root.mainloop()


if __name__ == "__main__":
    main()
