"""Assemble the fixed-width 8-bit ISA and optionally flash it to the Git bus."""

import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.bus import GitMotherboard

REG_MAP = {f"R{i}": i for i in range(8)}


def parse_int(token: str) -> int:
    token = token.strip()
    return int(token, 0)


def parse_reg(token: str) -> int:
    t = token.strip().upper()
    if t not in REG_MAP:
        raise ValueError(f"Invalid register '{token}' (expected R0..R7)")
    return REG_MAP[t]


def assemble(source: str, base_addr: int = 0x0200) -> bytes:
    labels: dict[str, int] = {}
    parsed_lines: list[tuple[int, str, list[str]]] = []
    pc = base_addr

    # Pass 1: resolve labels and compute byte offsets
    for line_no, raw_line in enumerate(source.splitlines(), start=1):
        line = raw_line.split(";", 1)[0].strip()
        if not line:
            continue

        if ":" in line:
            label_part, rest = line.split(":", 1)
            label = label_part.strip()
            if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", label):
                raise SyntaxError(f"Line {line_no}: invalid label '{label}'")
            if label in labels:
                raise SyntaxError(f"Line {line_no}: duplicate label '{label}'")
            labels[label] = pc
            line = rest.strip()
            if not line:
                continue

        parts = line.split(None, 1)
        mnemonic = parts[0].upper()
        operands = [op.strip() for op in parts[1].split(",")] if len(parts) > 1 else []

        parsed_lines.append((line_no, mnemonic, operands))
        if mnemonic == ".DB":
            pc += len(operands)
        else:
            pc += 4  # Every ISA instruction is fixed 32-bit (4 bytes)

    def resolve_addr(token: str) -> int:
        t = token.strip()
        return labels[t] if t in labels else parse_int(t)

    def resolve_byte(token: str) -> int:
        match = re.fullmatch(r"(LOW|HIGH)\(([A-Za-z_][A-Za-z0-9_]*)\)", token.strip(), re.IGNORECASE)
        if match:
            label = match.group(2)
            if label not in labels:
                raise ValueError(f"Unknown label '{label}'")
            address = labels[label]
            return address & 0xFF if match.group(1).upper() == "LOW" else (address >> 8) & 0xFF
        return parse_int(token) & 0xFF

    # Pass 2: encode machine code
    output = bytearray()
    for line_no, mnemonic, ops in parsed_lines:
        try:
            if mnemonic == ".DB":
                for op in ops:
                    output.append(parse_int(op) & 0xFF)
            elif mnemonic == "NOP":
                output.extend(b"\x00\x00\x00\x00")
            elif mnemonic == "HALT":
                output.extend(b"\x01\x00\x00\x00")
            elif mnemonic == "LDI":
                output.extend(bytes([0x02, parse_reg(ops[0]), resolve_byte(ops[1]), 0x00]))
            elif mnemonic == "MOV":
                output.extend(bytes([0x03, parse_reg(ops[0]), parse_reg(ops[1]), 0x00]))
            elif mnemonic == "LOAD":
                addr = resolve_addr(ops[1])
                output.extend(struct.pack("<BBH", 0x04, parse_reg(ops[0]), addr))
            elif mnemonic == "STORE":
                addr = resolve_addr(ops[1])
                output.extend(struct.pack("<BBH", 0x05, parse_reg(ops[0]), addr))
            elif mnemonic == "LOADR":
                output.extend(bytes([0x06, parse_reg(ops[0]), parse_reg(ops[1]), parse_reg(ops[2])]))
            elif mnemonic == "STORER":
                output.extend(bytes([0x07, parse_reg(ops[0]), parse_reg(ops[1]), parse_reg(ops[2])]))
            elif mnemonic == "ADD":
                output.extend(bytes([0x10, parse_reg(ops[0]), parse_reg(ops[1]), 0x00]))
            elif mnemonic == "SUB":
                output.extend(bytes([0x11, parse_reg(ops[0]), parse_reg(ops[1]), 0x00]))
            elif mnemonic == "XOR":
                output.extend(bytes([0x12, parse_reg(ops[0]), parse_reg(ops[1]), 0x00]))
            elif mnemonic == "AND":
                output.extend(bytes([0x13, parse_reg(ops[0]), parse_reg(ops[1]), 0x00]))
            elif mnemonic == "JMP":
                output.extend(struct.pack("<BBH", 0x20, 0x00, resolve_addr(ops[0])))
            elif mnemonic == "JZ":
                output.extend(struct.pack("<BBH", 0x21, 0x00, resolve_addr(ops[0])))
            elif mnemonic == "JNZ":
                output.extend(struct.pack("<BBH", 0x22, 0x00, resolve_addr(ops[0])))
            elif mnemonic == "CALL":
                output.extend(struct.pack("<BBH", 0x23, 0x00, resolve_addr(ops[0])))
            elif mnemonic == "RET":
                output.extend(b"\x24\x00\x00\x00")
            elif mnemonic == "CLS":
                output.extend(b"\x30\x00\x00\x00")
            elif mnemonic == "DRAW":
                output.extend(
                    bytes([0x31, parse_reg(ops[0]), parse_reg(ops[1]), parse_int(ops[2]) & 0xFF])
                )
            elif mnemonic == "INKEY":
                output.extend(bytes([0x40, parse_reg(ops[0]), 0x00, 0x00]))
            elif mnemonic == "DMAREAD":
                output.extend(struct.pack("<BBH", 0x50, parse_reg(ops[0]), resolve_addr(ops[1])))
            elif mnemonic == "DMAWRITE":
                output.extend(struct.pack("<BBH", 0x51, parse_reg(ops[0]), resolve_addr(ops[1])))
            else:
                raise ValueError(f"Unknown mnemonic '{mnemonic}'")
        except Exception as exc:
            raise SyntaxError(f"Line {line_no} ({mnemonic}): {exc}") from exc

    return bytes(output)


def main() -> None:
    if len(sys.argv) < 2:
        print("Usage: python tools/asm.py <program.asm> [--flash]")
        sys.exit(1)

    asm_path = sys.argv[1]
    should_flash = "--flash" in sys.argv

    with open(asm_path, "r", encoding="utf-8") as f:
        bytecode = assemble(f.read(), base_addr=0x0200)

    print(f"Assembled {len(bytecode)} bytes from {asm_path}:")
    print(" ", bytecode.hex(" ").upper())

    if should_flash:
        mb = GitMotherboard()
        ram = mb.read_chip("ram.bin")
        cpu = mb.read_chip("cpu.bin")

        # Write bytecode to RAM @ 0x0200 and reset CPU PC=0x0200, STATUS=RUNNING
        ram[0x0200 : 0x0200 + len(bytecode)] = bytecode
        struct.pack_into("<H", cpu, 0x00, 0x0200)
        cpu[0x05] = 0x00  # STATUS = RUNNING

        sha = mb.commit_chips(
            {"ram.bin": bytes(ram), "cpu.bin": bytes(cpu)},
            f"[ASM  #0001] FLASH {asm_path} ({len(bytecode)}B) -> ram.bin@0x0200, cpu.bin",
        )
        print(f"Flashed to origin/hw-bus @ {sha[:7]}!")


if __name__ == "__main__":
    main()
