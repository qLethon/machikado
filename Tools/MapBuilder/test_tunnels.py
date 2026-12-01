import json
import tempfile
import unittest
from pathlib import Path

from bake_district import MATERIAL_COUNT, VERTEX, append_placement, bake, mesh_batches

DISTRICT = Path(__file__).resolve().parents[2] / "Content/District"


class TunnelBakeTest(unittest.TestCase):
    def test_hollow_block_adds_inward_facing_surfaces(self):
        asset = DISTRICT / "Props/TerrainMaterials/block.mesh"
        unit = mesh_batches(asset)[MATERIAL_COUNT]
        out = bytearray()
        append_placement(
            out,
            unit,
            [0, 0, 52],
            0,
            False,
            box=[8, 6, 5],
            texture_aspect=1,
            hollow=True,
        )
        self.assertEqual(len(out), 2 * len(unit))
        inside = list(VERTEX.iter_unpack(out[len(unit) :]))
        self.assertEqual(min(v[2] for v in inside), 52.25)
        self.assertEqual(max(v[2] for v in inside), 56.75)
        self.assertTrue(any(v[2] == 52.25 and v[7] == 1 for v in inside))

    def test_cut_floor_and_export_a_textured_liner(self):
        # A vertical shaft through the reference workbench, and one liner face.
        cut = {
            "bounds": [-2, -2, 43, 2, 2, 49],
            "planes": [
                [1, 0, 0, 2],
                [-1, 0, 0, 2],
                [0, 1, 0, 2],
                [0, -1, 0, 2],
                [0, 0, 1, 49],
                [0, 0, -1, -43],
            ],
        }
        face = [
            [2, -2, 43, 0, 0, -1, 0, 0],
            [2, -2, 49, 0, 3, -1, 0, 0],
            [2, 2, 49, 2, 3, -1, 0, 0],
        ]
        data = {
            "version": 1,
            "stage": "workbench-day",
            "items": [],
            "tunnel_geometry": {
                "cuts": [cut],
                "liners": [{"texture": "metal-steel", "vertices": face}],
            },
        }
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            export = root / "Shaft.mapwar.json"
            export.write_text(json.dumps(data), encoding="utf-8")
            target = root / "district"
            bake(export, target, DISTRICT)
            result = mesh_batches(target / "district.mesh")
            empty = (-2, 2)
            street = list(VERTEX.iter_unpack(result[0]))
            self.assertFalse(
                any(
                    empty[0] < v[0] < empty[1]
                    and empty[0] < v[1] < empty[1]
                    and v[2] == 45
                    for v in street
                )
            )
            packed = b"".join(VERTEX.pack(*v) for v in face)
            self.assertIn(packed, result)
            self.assertNotEqual(
                result[0],
                mesh_batches(DISTRICT / "Stages/workbench-day/district.mesh")[0],
            )
