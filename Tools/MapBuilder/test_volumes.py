import json
import tempfile
import unittest
from pathlib import Path

from bake_district import bake, mesh_batches

DISTRICT = Path(__file__).resolve().parents[2] / "Content/District"


class BuilderVolumesTest(unittest.TestCase):
    def test_volumes_export_separately_from_the_visible_mesh(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "Volumes.mapwar.json"
            target = Path(folder) / "district"
            ids = ("volume-wall-box", "volume-wall-cylinder", "volume-fall-box")
            source.write_text(
                json.dumps(
                    {
                        "version": 1,
                        "stage": "workbench-day",
                        "items": [
                            {
                                "kind": "prop",
                                "prop": prop,
                                "position": [i, 0, 45],
                                "yaw_rad": 0.4,
                                "reflected": False,
                                "scale": 800,
                            }
                            for i, prop in enumerate(ids)
                        ],
                    }
                ),
                encoding="utf-8",
            )
            bake(source, target, DISTRICT)
            actual = json.loads((target / "district.json").read_text(encoding="utf-8"))[
                "builder_volumes"
            ]
            self.assertEqual(
                [v["kind"] for v in actual], ["wall-box", "wall-cylinder", "fall-box"]
            )
            self.assertEqual(
                [v["size"] for v in actual],
                [[3200, 320, 2400], [1600, 1600, 2400], [3200, 3200, 800]],
            )
            self.assertEqual(
                mesh_batches(target / "district.mesh"),
                mesh_batches(DISTRICT / "Stages/workbench-day/district.mesh"),
            )
