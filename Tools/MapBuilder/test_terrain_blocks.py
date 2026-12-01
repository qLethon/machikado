import json
import struct
import tempfile
import unittest
from pathlib import Path

from bake_district import (
    MATERIAL_COUNT,
    VERTEX,
    append_placement,
    bake,
    jpeg_aspect,
    mesh_batches,
)
from test_bake_district import first_stage_walk_batch

CATALOG = Path(__file__).resolve().parents[2] / "Content/District"


class TerrainBlockTest(unittest.TestCase):
    def test_non_square_texture_has_the_same_aspect_when_repeated(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wide.jpg"
            path.write_bytes(b"\xff\xd8\xff\xc2" + struct.pack(">HBHHB", 8, 8, 256, 512, 1))
            self.assertEqual(jpeg_aspect(path), 2)
        batch = b"".join(VERTEX.pack(x, y, 1, u, v, 0, 0, 1)
                         for x, y, u, v in ((0, 0, 0, 0), (1, 0, 1, 0), (1, 1, 1, 1)))
        output = bytearray()
        append_placement(output, batch, [0, 0, 0], 0, False, 1, [8, 2, 1], 2)
        self.assertEqual([v[3:5] for v in VERTEX.iter_unpack(output)], [(0, 0), (2, 0), (2, 1)])

    def test_builtin_palette_and_portable_texture(self):
        library = CATALOG / "Props/TerrainMaterials"
        palette = json.loads((library / "materials.json").read_text(encoding="utf-8"))
        self.assertEqual(len(palette), 6)
        self.assertTrue(all(len(group["textures"]) == 6 for group in palette))
        example = library / "stone-concrete.jpg"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            filename = root / "Block.mapwar.json"
            dest = root / "district"
            assets = root / "Textures"
            assets.mkdir()
            key = "user-" + "a"*32
            (assets / f"{key}.jpg").write_bytes(example.read_bytes())
            filename.write_text(json.dumps({
                "version": 1, "stage": "workbench-day", "items": [{
                    "kind": "prop", "prop": "terrain-block", "position": [11, 2, 45],
                    "yaw_rad": 0, "reflected": True, "scale": 1.5,
                    "box_size": [4, 2, 1], "texture": key,
                }]
            }), encoding="utf-8")
            bake(filename, dest, CATALOG)
            batches = mesh_batches(dest / "district.mesh")
            split = first_stage_walk_batch(CATALOG / "Stages/workbench-day")
            block = list(VERTEX.iter_unpack(batches[split]))
            self.assertEqual(len(block), 36)
            self.assertEqual([max(v[i] for v in block)-min(v[i] for v in block) for i in range(3)], [6, 3, 1.5])
            self.assertEqual(min(v[2] for v in block), 45)
            self.assertEqual(max(v[3] for v in block), 3)
            self.assertEqual((dest / "Facades" / f"Kannai_{split-MATERIAL_COUNT}.jpg").read_bytes(), example.read_bytes())
