"""Check ray-caster movement and framebuffer output without starting the loop."""

import math
import unittest

from tools.doom import HEIGHT, WIDTH, move_player, render_frame


class RaycasterTests(unittest.TestCase):
    def test_render_frame_matches_bus_framebuffer_size_and_is_visible(self) -> None:
        frame = render_frame(1.5, 1.5, 0.0)

        self.assertEqual(len(frame), HEIGHT * WIDTH // 8)
        self.assertTrue(any(frame))

    def test_turning_changes_view(self) -> None:
        facing_east = render_frame(1.5, 1.5, 0.0)
        facing_south = render_frame(1.5, 1.5, math.pi / 2)

        self.assertNotEqual(facing_east, facing_south)

    def test_movement_respects_walls_and_turns_in_place(self) -> None:
        blocked = move_player(10.8, 1.5, 0.0, ord("W"))
        turned = move_player(1.5, 1.5, 0.0, ord("D"))

        self.assertEqual(blocked, (10.8, 1.5, 0.0))
        self.assertEqual(turned[:2], (1.5, 1.5))
        self.assertAlmostEqual(turned[2], math.radians(12))


if __name__ == "__main__":
    unittest.main()
