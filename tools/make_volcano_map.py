#!/usr/bin/env python3
"""Build assets/maps/VOLCANO.LVL (#418) from the Grand Canyon layout.

The volcano shares the canyon's geometry (two terraces at 720, a 0-elevation
caldera and three flying 4x3 decks), so it starts from GRANDCANYON.LVL and:
  * renames the description to "Volcano" (the simulation keys the map on it),
  * names the power-up tiles in the dictionary and places a mirrored set of
    power-ups on both terraces,
  * keeps the four 2x2 vent cone corners empty (the simulation makes them rock).

Usage: python tools/make_volcano_map.py [--check]
--check only verifies that the committed file matches what this script builds.
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "assets" / "maps" / "GRANDCANYON.LVL"
DST = ROOT / "assets" / "maps" / "VOLCANO.LVL"
EMPTY = 0x7FFE
WIDTH, HEIGHT = 44, 36

# (tile id, dictionary name): combat, thief, bomber, mason.
POWERUPS = {62: "pu_comb", 63: "pu_thief", 64: "pu_bomb", 66: "pu_mason"}
# West terrace; the east side mirrors the columns (x -> 43 - x).
WEST_POWERUPS = [(3, 17, 64), (12, 9, 62), (12, 26, 66), (1, 25, 63)]
VENT_CONES = [(1, 1), (41, 1), (1, 33), (41, 33)]


def build() -> bytes:
    data = bytearray(SRC.read_bytes())
    version = struct.unpack_from("<I", data, 0)[0]
    if version != 8:
        raise SystemExit("GRANDCANYON.LVL is expected to be a version 8 map")
    desc = b"Volcano"
    data[10:40] = desc + b"\0" * (30 - len(desc))
    o = 40
    count = struct.unpack_from("<H", data, o)[0] + 1
    o += 2
    for tile, name in POWERUPS.items():
        if tile >= count:
            raise SystemExit("dictionary too short")
        raw = name.encode("ascii")
        data[o + tile * 11:o + tile * 11 + 11] = raw + b"\0" * (11 - len(raw))
    o += count * 11
    rows, cols = struct.unpack_from("<II", data, o)
    if (rows, cols) != (HEIGHT, WIDTH):
        raise SystemExit("unexpected grid size")
    o += 8
    layer2 = o + rows * cols * 6

    def cell(x: int, y: int) -> int:
        return layer2 + (y * cols + x) * 6

    for cx, cy in VENT_CONES:
        for dy in range(2):
            for dx in range(2):
                if struct.unpack_from("<H", data, cell(cx + dx, cy + dy))[0] != EMPTY:
                    raise SystemExit("a vent cone covers an object")
    for x, y, tile in WEST_POWERUPS:
        for px in (x, WIDTH - 1 - x):
            at = cell(px, y)
            if struct.unpack_from("<H", data, at)[0] != EMPTY:
                raise SystemExit(f"power-up cell {px},{y} is not empty")
            struct.pack_into("<HHH", data, at, tile, 1, (px << 8) | y)
    return bytes(data)


def main() -> int:
    data = build()
    if "--check" in sys.argv[1:]:
        same = DST.exists() and DST.read_bytes() == data
        print("VOLCANO.LVL is up to date" if same else "VOLCANO.LVL differs from the generator")
        return 0 if same else 1
    DST.write_bytes(data)
    print(f"wrote {DST.relative_to(ROOT)} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
