"""Defines the small bytecode CPU used by the original Git-backed RAM demo."""

from git_ram import GitBusRAM


class TinyGitCPU:
    """
    A minimal 8-bit virtual machine whose entire memory space lives on GitBusRAM.
    `pc` points to the next two-byte instruction; `acc` is its working value.
    STORE and OUT call GitBusRAM, so each guest write becomes a Git commit.

    Memory Map:
      0x0000 - 0x003F : Program bytecode
      0x0040 - 0x007F : Data / variables
      0x0080 - 0x00FF : Output buffer
    """

    # Opcodes
    OP_HALT = 0x00
    OP_LOAD = 0x01   # LOAD <addr>        -> ACC = RAM[addr]
    OP_STORE = 0x02  # STORE <addr>       -> RAM[addr] = ACC (pushes to Git!)
    OP_ADD = 0x03    # ADD <addr>         -> ACC = (ACC + RAM[addr]) & 0xFF
    OP_SET = 0x04    # SET <imm>          -> ACC = imm
    OP_OUT = 0x05    # OUT <out_offset>   -> RAM[0x80 + out_offset] = ACC

    def __init__(self, ram: GitBusRAM):
        self.ram = ram
        self.pc = 0x0000
        self.acc = 0

    def flash_program(self, program: bytes, initial_data: bytes = b"") -> None:
        self.ram.write(0x0000, program, label="flash bytecode")
        if initial_data:
            self.ram.write(0x0040, initial_data, label="init variables")

    def run(self, max_steps: int = 50) -> None:
        print("CPU powered on. Executing from Git-backed RAM...\n")
        for step in range(max_steps):
            opcode = self.ram.read(self.pc, 1)[0]

            if opcode == self.OP_HALT:
                print(f"[Step {step}] HALT @ 0x{self.pc:04X}")
                break

            operand = self.ram.read(self.pc + 1, 1)[0]
            self.pc += 2

            if opcode == self.OP_SET:
                self.acc = operand
                print(f"[Step {step}] SET {operand} -> ACC={self.acc}")

            elif opcode == self.OP_LOAD:
                val = self.ram.read(operand, 1)[0]
                self.acc = val
                print(f"[Step {step}] LOAD [0x{operand:02X}] -> ACC={self.acc}")

            elif opcode == self.OP_ADD:
                val = self.ram.read(operand, 1)[0]
                self.acc = (self.acc + val) & 0xFF
                print(f"[Step {step}] ADD [0x{operand:02X}] -> ACC={self.acc}")

            elif opcode == self.OP_STORE:
                print(f"[Step {step}] STORE ACC={self.acc} -> [0x{operand:02X}] (pushing to Git...)")
                self.ram.write(operand, bytes([self.acc]), label=f"STORE 0x{operand:02X}={self.acc}")

            elif opcode == self.OP_OUT:
                target = 0x0080 + operand
                print(f"[Step {step}] OUT ACC={self.acc} -> [0x{target:04X}] (pushing to Git...)")
                self.ram.write(target, bytes([self.acc]), label=f"OUT[{operand}]={self.acc}")

            else:
                raise RuntimeError(f"Unknown opcode 0x{opcode:02X} at 0x{self.pc - 2:04X}")
