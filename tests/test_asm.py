"""Verify label resolution and machine-code encoding in the 8-bit assembler."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools import asm


class AssemblerLabelByteTests(unittest.TestCase):
    def test_low_and_high_resolve_forward_label_addresses(self) -> None:
        program = asm.assemble(
            "LDI R6, LOW(sprite)\n"
            "LDI R7, HIGH(sprite)\n"
            "HALT\n"
            "sprite:\n"
            ".db 0xAA\n",
            base_addr=0x0200,
        )

        self.assertEqual(program[:8], bytes([0x02, 6, 0x0C, 0, 0x02, 7, 0x02, 0]))

    def test_sprite_pointers_match_label_locations_in_examples(self) -> None:
        for program_name in ("hello_sprite.asm", "move_sprite.asm"):
            with self.subTest(program=program_name):
                source = (Path(__file__).resolve().parents[1] / "programs" / program_name).read_text(
                    encoding="utf-8"
                )
                machine_code = asm.assemble(source)

                instructions = machine_code[:-8]
                immediate_by_register = {
                    instructions[offset + 1]: instructions[offset + 2]
                    for offset in range(0, len(instructions), 4)
                    if instructions[offset] == 0x02 and instructions[offset + 1] in (6, 7)
                }
                pointer = immediate_by_register[6] | (immediate_by_register[7] << 8)
                self.assertEqual(pointer, 0x0200 + len(machine_code) - 8)

    def test_unknown_label_in_byte_expression_is_reported(self) -> None:
        with self.assertRaisesRegex(SyntaxError, "Unknown label 'missing'"):
            asm.assemble("LDI R6, LOW(missing)\n")


if __name__ == "__main__":
    unittest.main()
