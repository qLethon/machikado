import json
import unittest
from pathlib import Path

from bake_district import jpeg_aspect


class TunnelMaterialTests(unittest.TestCase):
    def test_each_style_has_a_distinct_tile_for_every_surface(self):
        folder = (
            Path(__file__).resolve().parents[2]
            / "Content/District/Props/TerrainMaterials"
        )
        doc = json.loads((folder / "tunnel-materials.json").read_text(encoding="utf-8"))
        self.assertEqual(len(doc), 3)
        self.assertTrue(all(len(group["textures"]) == 6 for group in doc))
        tiles = set()
        for group in doc:
            for texture in group["textures"]:
                path = folder / f"{texture['id']}.jpg"
                self.assertEqual(jpeg_aspect(path), 1)
                tiles.add(path.read_bytes())
        self.assertEqual(len(tiles), 18)
