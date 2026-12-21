"""Render a small ray-cast maze into Git-backed VRAM and consume keyboard input."""

import math
import os
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.bus import GitMotherboard

WIDTH = 64
HEIGHT = 32
FOV = math.radians(60)
TURN_STEP = math.radians(12)
MOVE_STEP = 0.35
FRAME_DELAY = 0.5

WORLD_MAP = (
    "############",
    "#..........#",
    "#..##......#",
    "#..........#",
    "#....#.....#",
    "#....#..##.#",
    "#..........#",
    "#.##.......#",
    "#..........#",
    "#......##..#",
    "#..........#",
    "############",
)


def _is_open(x: float, y: float) -> bool:
    map_x = int(x)
    map_y = int(y)
    return (
        0 <= map_y < len(WORLD_MAP)
        and 0 <= map_x < len(WORLD_MAP[map_y])
        and WORLD_MAP[map_y][map_x] != "#"
    )


def move_player(
    x: float,
    y: float,
    angle: float,
    key_code: int,
) -> tuple[float, float, float]:
    if key_code in (ord("A"), ord("D")):
        direction = -1 if key_code == ord("A") else 1
        return x, y, (angle + direction * TURN_STEP) % math.tau

    if key_code not in (ord("W"), ord("S")):
        return x, y, angle

    direction = 1 if key_code == ord("W") else -1
    next_x = x + math.cos(angle) * MOVE_STEP * direction
    next_y = y + math.sin(angle) * MOVE_STEP * direction
    if _is_open(next_x, y):
        x = next_x
    if _is_open(x, next_y):
        y = next_y
    return x, y, angle


def render_frame(x: float, y: float, angle: float) -> bytes:
    """Cast one grid ray per screen column and pack lit pixels into VRAM bytes."""
    frame = bytearray(HEIGHT * WIDTH // 8)

    for column in range(WIDTH):
        # Spread rays across the field of view; grid stepping finds the first wall.
        ray_angle = angle + ((column + 0.5) / WIDTH - 0.5) * FOV
        ray_x = math.cos(ray_angle)
        ray_y = math.sin(ray_angle)
        map_x = int(x)
        map_y = int(y)

        delta_x = abs(1 / ray_x) if ray_x else math.inf
        delta_y = abs(1 / ray_y) if ray_y else math.inf
        step_x = 1 if ray_x >= 0 else -1
        step_y = 1 if ray_y >= 0 else -1
        side_x = (map_x + 1 - x) * delta_x if step_x > 0 else (x - map_x) * delta_x
        side_y = (map_y + 1 - y) * delta_y if step_y > 0 else (y - map_y) * delta_y
        hit_side = 0

        for _ in range((len(WORLD_MAP) + len(WORLD_MAP[0])) * 2):
            if side_x < side_y:
                side_x += delta_x
                map_x += step_x
                hit_side = 0
            else:
                side_y += delta_y
                map_y += step_y
                hit_side = 1
            if not (0 <= map_y < len(WORLD_MAP) and 0 <= map_x < len(WORLD_MAP[map_y])):
                break
            if WORLD_MAP[map_y][map_x] == "#":
                break

        # A nonzero minimum prevents a zero-distance hit from drawing an infinite wall.
        distance = max(0.25, side_x - delta_x if hit_side == 0 else side_y - delta_y)
        wall_height = min(HEIGHT, int(HEIGHT / distance))
        wall_top = (HEIGHT - wall_height) // 2
        wall_bottom = wall_top + wall_height

        for row in range(wall_top, wall_bottom):
            if (column + row + hit_side * 2) % 5 == 0:
                continue
            byte_index = row * (WIDTH // 8) + column // 8
            frame[byte_index] |= 0x80 >> (column % 8)

    return bytes(frame)


def main() -> None:
    repo_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    motherboard = GitMotherboard(repo_dir=repo_dir, branch="hw-bus")
    player_x, player_y, angle = 1.5, 1.5, 0.0
    frame_number = 0

    print("Git-Bus Raycaster online. Use W/S to move and A/D to turn; Ctrl+C to stop.")
    try:
        while True:
            io_state = motherboard.read_chip("io.bin")
            updates = {"vram.bin": render_frame(player_x, player_y, angle)}

            if io_state[0x01] == 0x01:
                key_code = io_state[0x00]
                player_x, player_y, angle = move_player(
                    player_x, player_y, angle, key_code
                )
                io_state[0x01] = 0x00
                updates["io.bin"] = bytes(io_state)

            frame_number += 1
            message = f"[RAYCAST #{frame_number:04d}] FRAME ({player_x:.1f}, {player_y:.1f}) -> vram.bin"
            commit = motherboard.commit_chips(updates, message)
            print(f"{message} [{commit[:7]}]")
            time.sleep(FRAME_DELAY)
    except KeyboardInterrupt:
        print("\nRaycaster stopped.")


if __name__ == "__main__":
    main()
