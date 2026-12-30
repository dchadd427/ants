#!/usr/bin/env python3
"""The Map Maker's 3D sprite atlas (assets/ui_3d/mapmaker_atlas_3d/; docs/MAP_EDITOR.md, "Sprites"; run by ./run_tests.sh --tools and by CI).

Verifies:
  - atlas.json, ground.png, and objects.png exist, decode as valid PNGs, and carry zero legacy /asset_catalog/sprites/ fetches;
  - all 239 ground tiles (431..669), all editor objects, plants, hills, food stages, starting ants, and directional ant facings are packed cleanly with >=1px margins;
  - the 1,344 animation names match docs/chd_table4_animations.json;
  - Dockerfile, build_web.sh, nginx.conf, and ci.yml carry the 3D atlas cleanly.
"""
import json
import os
import re
import struct
import sys
import unittest
import zlib

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from private_files import needs  # noqa: E402

ATLAS_DIR = os.path.join(REPO, "assets", "ui_3d", "mapmaker_atlas_3d")
TABLE = os.path.join(REPO, "docs", "chd_table4_animations.json")
EMPTY2 = 0x7FFE
ANT_TYPES = {"worker": 811, "grenadier": 963, "carpenter": 676, "medic": 774, "bomber": 1085, "fighter": 897}
ANT_FACES = (676, 774, 811, 897, 963, 1085)


def read(*parts):
    with open(os.path.join(REPO, *parts), encoding="utf-8") as f:
        return f.read()


def png_info(path):
    """(width, height, depth, color_type) of any valid PNG, verifying signature and every chunk's CRC32."""
    with open(path, "rb") as f:
        data = f.read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "%s is not a PNG" % path
    at, header, has_idat = 8, None, False
    while at < len(data):
        n, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + n]
        if zlib.crc32(kind + body) & 0xFFFFFFFF != struct.unpack(">I", data[at + 8 + n:at + 12 + n])[0]:
            raise AssertionError("a chunk of %s has a bad checksum" % path)
        at += 12 + n
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            has_idat = True
    assert header is not None and has_idat, "%s is missing IHDR or IDAT" % path
    w, h, depth, color, _c, _f, interlace = header
    assert depth == 8 and interlace == 0 and color in (2, 3, 6), "%s: unexpected PNG format (%d, %d, %d)" % (path, depth, color, interlace)
    return w, h, depth, color


def library_anchors():
    """{tile_id: count} of every anchored layer-2 tile across the six original maps and the players' maps."""
    found = {}
    for folder in (os.path.join(REPO, "assets", "maps"), os.path.join(REPO, "Community-Maps")):
        if not os.path.isdir(folder):
            continue
        for name in sorted(os.listdir(folder)):
            if not name.lower().endswith(".lvl"):
                continue
            with open(os.path.join(folder, name), "rb") as f:
                b = f.read()
            version = struct.unpack_from("<I", b, 0)[0]
            at = 40 if version == 8 else 18 + struct.unpack_from("<H", b, 16)[0]
            at += 2 + 11 * (struct.unpack_from("<H", b, at)[0] + 1)
            rows, columns = struct.unpack_from("<II", b, at)
            if version == 8:
                rows, columns = rows & 0xFFFF, columns & 0xFFFF
            at += 8
            layer2 = at + 6 * rows * columns
            for i in range(rows * columns):
                tile, flags = struct.unpack_from("<HH", b, layer2 + 6 * i)
                if tile != EMPTY2 and flags & 1:
                    found[tile] = found.get(tile, 0) + 1
    return found


class TheAtlas(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(os.path.join(ATLAS_DIR, "atlas.json"), encoding="utf-8") as f:
            cls.index = json.load(f)
        cls.sizes = {name: os.path.getsize(os.path.join(ATLAS_DIR, name)) for name in ("ground.png", "objects.png", "atlas.json")}
        with open(TABLE, encoding="utf-8") as f:
            cls.table = json.load(f)
        cls.scale = cls.index.get("scale", 1)
        gw, gh, _, _ = png_info(os.path.join(ATLAS_DIR, "ground.png"))
        ow, oh, _, _ = png_info(os.path.join(ATLAS_DIR, "objects.png"))
        cls.ground = (gw, gh)
        cls.objects = (ow, oh)

    def parts(self, ident):
        return [(f["sprite_index"], f["dx"], f["dy"]) for f in self.table[ident]["subitems"][0]["frames"]]

    def test_the_index_names_every_animation_and_is_self_contained_3d(self):
        self.assertEqual(self.index["names"], [e["name"] for e in self.table])
        self.assertEqual(len(set(self.index["names"])), 1344, "no two animations have the same name")
        items, far = self.index["objects"]["items"], self.index["far"]
        self.assertEqual(far, {}, "3D atlas is self-contained with zero legacy /asset_catalog/sprites/ fetches")
        self.assertGreaterEqual(len(items), 240, "3D atlas carries all editor and library objects in objects.png")
        for ident in (339, 340, 281, 282, 335, 346):
            self.assertIn(str(ident), items, "tile %d (%s): its picture is there" % (ident, self.table[ident]["name"]))

    def test_every_ground_tile_has_its_cell_and_average_color(self):
        g = self.index["ground"]
        self.assertEqual((g["first"], g["count"], g["columns"]), (431, 239, 16))
        w, h = self.ground
        cell = 32 * self.scale
        self.assertEqual((w, h), (g["columns"] * cell, 15 * cell), "the 239 tiles in rows of 16")
        self.assertEqual((g["w"], g["h"]), (w, h))
        self.assertEqual(len(g["avg"]), 239 * 6)
        self.assertRegex(g["avg"], r"^[0-9a-f]{1434}$")
        for ident in (431, 439, 476, 485, 487, 571, 669):
            at = (ident - 431) * 6
            self.assertRegex(g["avg"][at:at + 6], r"^[0-9a-f]{6}$", "tile %d" % ident)

    def test_every_object_that_the_editor_offers_is_in_the_sheet_with_its_picture_and_offset(self):
        script = r"""
const P = require(%r), B = require(%r), pick = (l) => (l || []).map((r) => r[0]);
console.log(JSON.stringify({ objects: pick(P.OBJECTS), plants: pick(P.PLANTS), bigger: pick(P.BIGGER), hills: B.TEAMS.map((t) => t.hill), food: Object.keys(B.FOOD_NAMES).map(Number), stages: [].concat.apply([], Object.keys(B.FOOD).map((n) => B.FOOD[n].stages.map((s) => s[1]))).filter((t) => t !== 0x7FFE) }));
""" % (os.path.join(REPO, "web", "front", "mapmaker_palette.js"), os.path.join(REPO, "web", "front", "mapmaker_blocks.js"))
        import shutil
        import subprocess
        node = shutil.which("node")
        if not node:
            self.skipTest("node is not installed: the list of what the editor offers is read by it")
        offered = json.loads(subprocess.run([node, "-e", script], capture_output=True, text=True, check=True).stdout)
        wanted = set(offered["objects"]) | set(offered["plants"]) | set(offered["bigger"]) | set(offered["hills"]) | set(offered["food"]) | set(offered["stages"]) | {self.index["ant"], 129, 130, 131, 132}
        self.assertEqual(len(offered["bigger"]), 29)
        items = self.index["objects"]["items"]
        for ident in sorted(wanted):
            self.assertIn(str(ident), items, "tile %d (%s) that the editor offers has no picture in the sheet" % (ident, self.table[ident]["name"]))
        self.assertEqual(self.index["ant"], 811)
        self.assertEqual(self.table[811]["name"], "agst301")
        w, h = self.objects
        self.assertEqual((self.index["objects"]["w"], self.index["objects"]["h"]), (w, h))
        boxes = []
        for key, (x, y, iw, ih, dx, dy, avg) in items.items():
            self.assertTrue(iw > 0 and ih > 0, "tile %s has positive size" % key)
            self.assertTrue(x >= 1 and y >= 1 and x + iw + 1 <= w and y + ih + 1 <= h, "tile %s is inside the sheet with a margin of a pixel" % key)
            boxes.append((int(key), x, y, x + iw, y + ih))
            self.assertTrue(0 <= avg <= 0xFFFFFF)
        ants = self.index["ants"]
        self.assertEqual(sorted(ants), ["black", "blue", "green", "red"])
        ant_it = items["811"]
        self.assertEqual(ants["black"], ant_it[:2])
        aw, ah = ant_it[2], ant_it[3]
        for team in ("blue", "red", "green"):
            ax, ay = ants[team]
            self.assertTrue(ax >= 1 and ay >= 1 and ax + aw + 1 <= w and ay + ah + 1 <= h)
            boxes.append(("ant_" + team, ax, ay, ax + aw, ay + ah))
        for i, a in enumerate(boxes):
            for b in boxes[i + 1:]:
                self.assertTrue(a[3] + 1 <= b[1] or b[3] + 1 <= a[1] or a[4] + 1 <= b[2] or b[4] + 1 <= a[2], "pictures %s and %s are a pixel apart at least" % (a[0], b[0]))

    def test_every_type_of_standing_ant_has_the_pictures_of_the_four_directions_a_start_ant_can_face(self):
        items, w, h = self.index["objects"]["items"], self.objects[0], self.objects[1]
        faces, boxes = self.index["faces"], []
        self.assertEqual(sorted(faces), sorted(str(k) for k in ANT_FACES))
        self.assertEqual(sorted(ANT_FACES), sorted(ANT_TYPES.values()))
        for south, ids in faces.items():
            name = self.table[int(south)]["name"]
            self.assertTrue(name.endswith("st301"), name)
            self.assertEqual([self.table[i]["name"] for i in ids], [name[:-5] + "st801", name[:-5] + "st901", name[:-5] + "st201"])
            for ident in ids:
                self.assertIn(str(ident), items)
                self.assertEqual(sorted(self.index["antFaces"][str(ident)]), ["black", "blue", "green", "red"])
                it = items[str(ident)]
                self.assertEqual(self.index["antFaces"][str(ident)]["black"], it[:2])
                for team in ("blue", "red", "green"):
                    ax, ay = self.index["antFaces"][str(ident)][team]
                    self.assertTrue(ax >= 1 and ay >= 1 and ax + it[2] + 1 <= w and ay + it[3] + 1 <= h)
                    boxes.append(("%d_%s" % (ident, team), ax, ay, ax + it[2], ay + it[3]))
        for i, a in enumerate(boxes):
            for b in boxes[i + 1:]:
                self.assertTrue(a[3] + 1 <= b[1] or b[3] + 1 <= a[1] or a[4] + 1 <= b[2] or b[4] + 1 <= a[2], "pictures %s and %s are a pixel apart at least" % (a[0], b[0]))

    def test_plants_and_library_objects_are_present_in_the_3d_sheet(self):
        items = self.index["objects"]["items"]
        self.assertGreater(items["421"][3], 100, "3D flower1 is full-height with stem")
        for ident in (410, 411, 412, 413, 414, 415, 416, 420, 421, 358, 359, 360, 300, 328):
            self.assertIn(str(ident), items)
        anchored = library_anchors()
        drawable = set(map(int, items))
        self.assertGreater(len(drawable & set(anchored)), 150)
        weight = sum(n for t, n in anchored.items() if t in drawable)
        self.assertGreater(weight / sum(anchored.values()), 0.99)

    def test_the_3d_atlas_files_are_within_size_bounds(self):
        self.assertLess(self.sizes["ground.png"], 500000, "3D 2x ground.png")
        self.assertLess(self.sizes["objects.png"], 4500000, "3D 2x objects.png")
        self.assertLess(self.sizes["atlas.json"], 42500, "3D atlas.json")


class ThePlacesThatCarryIt(unittest.TestCase):
    @needs("Dockerfile")
    def test_the_dockerfile_copies_the_3d_atlas(self):
        text = read("Dockerfile")
        runner = re.search(r"(?m)^FROM nginx:alpine(@\S+)? AS runner", text).start()
        self.assertIn("COPY assets/ui_3d/mapmaker_atlas_3d/ /src/assets/ui_3d/mapmaker_atlas_3d/", text)
        self.assertIn("cp -a /src/assets/ui_3d/mapmaker_atlas_3d/. /src/web_stage/html/mapmaker_atlas_3d/", text)
        copy_runner = text.index("COPY --from=web-stage /src/web_stage/html/ /usr/share/nginx/html/")
        self.assertGreater(copy_runner, runner, "the runner copies the assembled web root with the 3D map maker atlas")
        self.assertNotIn("COPY asset_catalog/sprites/", text, "the image never copies legacy 1998 sprites")

    @needs("Dockerfile", ".dockerignore")
    def test_the_image_build_still_has_nothing_of_docs(self):
        lines = read(".dockerignore").splitlines()
        self.assertIn("docs", lines)
        self.assertEqual([l for l in lines if l.startswith("!docs")], [])
        self.assertNotRegex(read("Dockerfile"), r"(?m)^COPY\s+(--\S+\s+)*docs")

    def test_the_local_web_build_copies_the_3d_atlas(self):
        script = read("scripts/build_web.sh")
        self.assertIn("assets/ui_3d/mapmaker_atlas_3d", script)
        self.assertNotIn("tools/map_atlas.py", script)

    @needs("docker/nginx.conf")
    def test_nginx_revalidates_the_atlas(self):
        conf = read("docker", "nginx.conf")
        block = re.search(r"location \^~ /mapmaker_atlas_3d/ \{(.*?)\n    \}", conf, re.S)
        self.assertTrue(block)
        self.assertIn('add_header Cache-Control "no-cache, must-revalidate" always;', block.group(1))
        self.assertIn("try_files $uri =404;", block.group(1))

    @needs(".github/workflows/ci.yml", "Dockerfile")
    def test_the_ci_checks_that_the_image_has_the_atlas_and_the_scripts_that_load_it(self):
        text = read(".github", "workflows", "ci.yml")
        for name in ("front/mapmaker_ground.js", "front/mapmaker_sprites.js", "mapmaker_atlas_3d/atlas.json", "mapmaker_atlas_3d/ground.png", "mapmaker_atlas_3d/objects.png"):
            self.assertIn(name, text, name)


if __name__ == "__main__":
    unittest.main()
