import json
import tempfile
import unittest
from pathlib import Path

from bake_district import MATERIAL_COUNT, VERTEX, append_placement, bake, mesh_batches

CATALOG = Path(__file__).resolve().parents[2] / "Content/District"


def first_stage_walk_batch(stage):
    manifest = json.loads((stage / "district.json").read_text(encoding="utf-8"))
    materials = manifest["stage"]["materials"]
    return MATERIAL_COUNT + min(
        int(Path(data["sheet"]).stem.removeprefix("Kannai_"))
        for name, data in materials.items()
        if name.endswith("@walk")
    )


class BakeDistrictTest(unittest.TestCase):
    def test_stage_round_trip(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "Fixture.mapwar.json"
            target = Path(folder) / "district"
            source.write_text(json.dumps({
                "version": 1, "stage": "workbench-day", "items": [
                    {"kind": "prop", "prop": "binder_notebook", "position": [12, 0, 45],
                     "yaw_rad": 0.2, "reflected": True, "scale": 1.35},
                    {"kind": "pad", "position": [0, 0, 45], "landing": [10, 0, 45], "yaw_rad": 0},
                    {"kind": "red", "position": [-10, 0, 45], "yaw_rad": 0},
                    {"kind": "antenna", "position": [0, 4, 45], "yaw_rad": 0},
                ],
            }), encoding="utf-8")
            bake(source, target, CATALOG)
            stage = CATALOG / "Stages/workbench-day"
            base = mesh_batches(stage / "district.mesh")
            actual = mesh_batches(target / "district.mesh")
            self.assertGreater(len(actual), len(base))
            split = first_stage_walk_batch(stage)
            self.assertEqual(actual[:split], base[:split])
            self.assertEqual(actual[-(len(base) - split):], base[split:])
            prop = mesh_batches(CATALOG / "Props/binder_notebook/prop.mesh")[MATERIAL_COUNT]
            base_height = max(v[2] for v in VERTEX.iter_unpack(prop))
            self.assertAlmostEqual(max(v[2] for v in VERTEX.iter_unpack(actual[split])), 45+base_height*1.35, places=4)
            self.assertEqual(len(list((target / "Facades").glob("*.jpg"))), len(actual) - MATERIAL_COUNT)
            district = json.loads((target / "district.json").read_text(encoding="utf-8"))
            self.assertEqual(district["jump_pads"][-1]["landing"], [10, 0, 45])
            self.assertEqual(district["authored_spawns"][0]["team"], "red")
            self.assertEqual(district["scanner_spot"], [0, 4, 45])
            # The minimap is redrawn from the placed props over the build surface square.
            from chart_render import read_png
            self.assertEqual(district["chart"]["center"], [0.0, 0.0])
            self.assertGreater(district["chart"]["extent"], 45)
            width, height, rows = read_png(target / "chart.png")
            self.assertEqual((width, height), (800, 800))
            self.assertGreater(len(set(rows[height // 2][i:i + 3] for i in range(0, width * 3, 3))), 2)
            self.assertEqual(read_png(target / "selector.png")[:2], (1280, 720))
            with self.assertRaises(FileExistsError):
                bake(source, target, CATALOG)

    def test_mirror_preserves_winding_and_normal(self):
        triangle = b"".join(VERTEX.pack(*p, 0, 0, 0, 0, 1)
                            for p in ((0, 0, 0), (1, 0, 0), (0, 1, 0)))
        out = bytearray()
        append_placement(out, triangle, [2, 3, 4], 0, True)
        xyz = [v[:3] for v in VERTEX.iter_unpack(out)]
        self.assertEqual(xyz, [(2, 3, 4), (2, 2, 4), (3, 3, 4)])
        self.assertTrue(all(v[-1] == 1 for v in VERTEX.iter_unpack(out)))

    def test_scaling_keeps_the_base_and_normals_and_rejects_invalid_scale(self):
        triangle = b"".join(VERTEX.pack(*p, 0, 0, 0, 0, 1)
                            for p in ((0, 0, 0), (1, 0, 0), (0, 1, 1)))
        out = bytearray()
        append_placement(out, triangle, [2, 3, 4], 0, True, 2.0)
        vertices = list(VERTEX.iter_unpack(out))
        self.assertEqual([v[:3] for v in vertices], [(2, 3, 4), (2, 1, 6), (4, 3, 4)])
        self.assertTrue(all(v[-3:] == (0, 0, 1) for v in vertices))
        for scale in (0, 9, True, float("nan")):
            with self.subTest(scale=scale), self.assertRaises(ValueError):
                append_placement(bytearray(), triangle, [2, 3, 4], 0, False, scale)

    def test_rejects_invalid_stage(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "Bad.mapwar.json"
            target = Path(folder) / "district"
            source.write_text('{"version":1,"stage":"../elsewhere","items":[]}', encoding="utf-8")
            with self.assertRaises(ValueError):
                bake(source, target, CATALOG)
            self.assertFalse(target.exists())


if __name__ == "__main__":
    unittest.main()
