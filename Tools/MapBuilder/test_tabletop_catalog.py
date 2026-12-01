"""Check the shipped tabletop assets without requiring Blender or the vendor ZIPs."""
import json
import math
import struct
import unittest
import zlib
from collections import Counter
from pathlib import Path

PROPS = Path(__file__).resolve().parents[2] / "Content/District/Props"
KITS = {"toy-car-kit": 63, "furniture-kit": 22, "food-kit": 50, "brick-kit": 37}


class TabletopCatalogTest(unittest.TestCase):
    def test_new_props_include_medium_height_platforms(self):
        props = json.loads((PROPS / "props.json").read_text(encoding="utf-8"))["props"]
        bricks = [p for p in props.values() if p["kit"] == "brick-kit"]
        food = [p for p in props.values() if p["kit"] == "food-kit"]
        self.assertGreaterEqual(sum(1.15 <= p["size_m"][2] <= 1.8 for p in bricks), 20)
        self.assertGreaterEqual(sum(1.15 <= p["size_m"][2] <= 1.8 for p in food), 25)
        square = props["kenney-brick-kit-bevel-hq-brick-2x2"]["size_m"]
        self.assertGreater(min(square[:2]), 1.6)
        self.assertAlmostEqual(square[2], 1.49, delta=.04)

    def test_toy_cars_are_larger_without_resizing_the_course(self):
        props = json.loads((PROPS / "props.json").read_text(encoding="utf-8"))["props"]
        straight = props["kenney-toy-car-kit-track-narrow-straight"]
        wide = props["kenney-toy-car-kit-track-wide-straight"]
        self.assertAlmostEqual(max(straight["size_m"]), 7.5)
        cars = {key: prop for key, prop in props.items() if key.startswith("kenney-toy-car-kit-vehicle-")}
        self.assertEqual(len(cars), 8)
        racer = cars["kenney-toy-car-kit-vehicle-racer"]
        self.assertGreater(racer["size_m"][2], 1.55)  # Standing runner height.
        self.assertGreater(racer["size_m"][1], 3.5)
        for key, car in cars.items():
            with self.subTest(key=key):
                self.assertAlmostEqual(car["scale"] / straight["scale"], 2.5, places=3)
                self.assertLess(car["size_m"][0], wide["size_m"][0])

    def test_shipped_presets_match_their_geometry_and_palette_metadata(self):
        props = json.loads((PROPS / "props.json").read_text(encoding="utf-8"))["props"]
        items = {key: prop for key, prop in props.items() if prop["kit"] in KITS}
        self.assertEqual(Counter(prop["kit"] for prop in items.values()), KITS)
        for key, prop in items.items():
            with self.subTest(key=key):
                self.assertEqual(prop["license"], "CC0 1.0")
                self.assertTrue(prop["name"])
                self.assertIn(prop["role"], ("cover", "terrain"))
                folder = PROPS / key
                data = (folder / "prop.mesh").read_bytes()
                magic, length = struct.unpack_from("<4sI", data)
                self.assertEqual(magic, b"MWZ4")
                raw = zlib.decompress(data[8:])
                self.assertEqual(len(raw), length)
                version, batches = struct.unpack_from("<4sI", raw)
                self.assertEqual(version, b"MW04")
                self.assertEqual(batches, 9 + prop["sheets"])
                lo, hi = [math.inf] * 3, [-math.inf] * 3
                offset = 8
                vertices = 0
                for batch in range(batches):
                    count, = struct.unpack_from("<I", raw, offset)
                    offset += 4
                    if batch < 9:
                        self.assertEqual(count, 0)
                    else:
                        self.assertGreater(count, 0)
                        self.assertTrue((folder / "Facades" / f"Kannai_{batch-9}.jpg").is_file())
                    for i in range(count):
                        for axis, coordinate in enumerate(struct.unpack_from("<3f", raw, offset + i * 32)):
                            self.assertTrue(math.isfinite(coordinate))
                            lo[axis], hi[axis] = min(lo[axis], coordinate), max(hi[axis], coordinate)
                    offset += count * 32
                    vertices += count
                self.assertEqual(offset, len(raw))
                self.assertEqual(vertices, 3 * prop["triangles"])
                self.assertAlmostEqual(lo[2], 0)
                for axis in range(3):
                    self.assertAlmostEqual(hi[axis] - lo[axis], prop["size_m"][axis], delta=.00051)
                icon = (folder / "icon.png").read_bytes()
                self.assertEqual(icon[:8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual(struct.unpack_from(">IIBB", icon, 16), (256, 256, 8, 6))
