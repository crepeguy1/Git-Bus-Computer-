"""Verify VGA text memory is decoded into the native display's 80x25 frame."""

import unittest

from pc.display import TEXT_BYTES, TEXT_VIDEO_ADDRESS, decode_text_frame


class PcTextDisplayTests(unittest.TestCase):
    def test_decodes_character_cells_from_vga_text_memory(self) -> None:
        memory = bytearray(TEXT_VIDEO_ADDRESS + TEXT_BYTES)
        memory[TEXT_VIDEO_ADDRESS:TEXT_VIDEO_ADDRESS + 4] = b"H\x07i\x0F"
        last_cell = TEXT_VIDEO_ADDRESS + (25 * 80 - 1) * 2
        memory[last_cell:last_cell + 2] = b"Z\x07"

        frame = decode_text_frame(bytes(memory))
        rows = frame.splitlines()

        self.assertEqual(len(rows), 25)
        self.assertTrue(all(len(row) == 80 for row in rows))
        self.assertEqual(rows[0][:3], "Hi ")
        self.assertEqual(rows[-1][-1], "Z")

    def test_rejects_ram_without_complete_text_buffer(self) -> None:
        with self.assertRaisesRegex(ValueError, "too small"):
            decode_text_frame(bytes(TEXT_VIDEO_ADDRESS + TEXT_BYTES - 1))


if __name__ == "__main__":
    unittest.main()
