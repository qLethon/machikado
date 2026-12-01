import json
import tempfile
import unittest
from pathlib import Path

from bake_district import MATERIAL_COUNT, VERTEX, bake, mesh_batches
from test_bake_district import first_stage_walk_batch

DISTRICT = Path(__file__).resolve().parents[2] / "Content/District"


class DeskKitTests(unittest.TestCase):
    def test_catalog_is_complete_and_meshes_match_base_dimensions(self):
        props = DISTRICT / "Props"
        kit = json.loads((props / "desk-kit.json").read_text(encoding="utf-8"))["props"]
        self.assertEqual(len(kit), 54)
        for name, entry in kit.items():
            with self.subTest(name=name):
                path = props / name
                self.assertEqual(entry["role"], "container")
                batches = mesh_batches(path / "prop.mesh")
                points = list(VERTEX.iter_unpack(batches[MATERIAL_COUNT]))
                self.assertEqual(min(v[2] for v in points), 0)
                self.assertEqual(len(batches), MATERIAL_COUNT + 1)
                for i, size in enumerate(entry["size_m"]):
                    self.assertAlmostEqual(
                        max(v[i] for v in points) - min(v[i] for v in points),
                        size,
                        places=5,
                    )
                self.assertTrue(all(0 < v[3] < 1 and 0 < v[4] < 1 for v in points))
                if entry["shape"] == "cup":
                    self.assertGreater(len(points), 300)
                else:
                    self.assertEqual(len(points), 36)
                self.assertTrue((path / "Facades/Kannai_0.jpg").is_file())
                self.assertTrue((path / "icon.png").is_file())
        for name in kit:
            if name.endswith("-small"):
                sizes = [
                    kit[name.removesuffix("small") + size]["size_m"]
                    for size in ("small", "medium", "large")
                ]
                self.assertTrue(all(a < b < c for a, b, c in zip(*sizes)))

    def test_export_bakes_the_authored_positions_and_uniform_scale(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "Containers.mapwar.json"
            target = Path(folder) / "district"
            parts = ("desk-kit-tool-large", "desk-kit-coffee-medium")
            source.write_text(
                json.dumps(
                    {
                        "version": 1,
                        "stage": "workbench-day",
                        "symmetry_origin": [-10, 4, 45],
                        "items": [
                            {
                                "kind": "prop",
                                "prop": name,
                                "position": [9 + i * 4, 0, 45],
                                "yaw_rad": 0,
                                "reflected": False,
                                "scale": (1.25, 0.75)[i],
                            }
                            for i, name in enumerate(parts)
                        ],
                    }
                ),
                encoding="utf-8",
            )
            bake(source, target, DISTRICT)
            batches = mesh_batches(target / "district.mesh")
            split = first_stage_walk_batch(DISTRICT / "Stages/workbench-day")
            sizes = ((6.1, 2.9, 2.05), (1.35, 1.35, 1.65))
            for batch, x, size, scale in zip(
                batches[split:split + 2], (9, 13), sizes, (1.25, 0.75)
            ):
                points = list(VERTEX.iter_unpack(batch))
                self.assertAlmostEqual(
                    (min(v[0] for v in points) + max(v[0] for v in points)) / 2,
                    x,
                    places=5,
                )
                self.assertEqual(min(v[2] for v in points), 45)
                for axis, length in enumerate(size):
                    self.assertAlmostEqual(
                        max(v[axis] for v in points) - min(v[axis] for v in points),
                        length * scale,
                        places=5,
                    )
