#!/usr/bin/env python3
"""Community-Maps preview metadata checks (run by ./run_tests.sh --tools and CI).

Verifies that Community-Maps/previews.json lists exactly the maps of maps.json with matching hashes,
and that the retired legacy 2D Community-Maps/previews/ folder stays removed (all previews are
generated in 3D from .lvl layouts).
"""
import json
import os
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
FOLDER = os.path.join(REPO, "Community-Maps")
ENCODING = "webp-300-q85"


def picture_name(level_file):
    return os.path.splitext(level_file)[0] + ".webp"


class TheFolder(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(os.path.join(FOLDER, "maps.json"), encoding="utf-8") as f:
            cls.maps = {m["file"]: m for m in json.load(f)["maps"]}
        with open(os.path.join(FOLDER, "previews.json"), encoding="utf-8") as f:
            cls.index = json.load(f)

    def test_the_index_lists_exactly_the_maps_of_maps_json_with_their_hashes(self):
        self.assertEqual(sorted(self.index), sorted(self.maps))
        for file, entry in self.index.items():
            self.assertEqual(sorted(entry), ["encoding", "hash", "picture"], file)
            self.assertEqual(entry["encoding"], ENCODING, file)
            self.assertEqual(entry["hash"], self.maps[file]["hash"], file)
            self.assertEqual(entry["picture"], picture_name(file), file)

    def test_legacy_2d_previews_folder_is_retired(self):
        self.assertFalse(
            os.path.exists(os.path.join(FOLDER, "previews")),
            "Legacy 2D Community-Maps/previews/ folder should stay removed; 3D previews are rendered from .lvl files.",
        )


if __name__ == "__main__":
    unittest.main()
