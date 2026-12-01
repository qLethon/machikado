"""Layout regressions for the Builder-only stage presets."""
import unittest
from unittest.mock import patch

import stages
from PIL import Image
from stage import Stage

LARGE = {
    "assembly-table": (180, 105),
    "gym-mat": (200, 150),
    "depot-plaza": (220, 160),
}


def layout(name):
    with (patch.object(Stage, "write", autospec=True) as sink,
          patch.object(stages, "photo_sheet", return_value=Image.new("RGB", (32, 32))),
          patch.object(stages, "window_view", return_value=Image.new("RGB", (32, 32)))):
        stages.BUILDERS[name]()
    return sink.call_args.args[0]


def reflected(points):
    return {(-x, y, z) for x, y, z in points}


def xyz(rows):
    return {tuple(round(float(v), 3) for v in row[:3]) for row in rows}


class StageLayouts(unittest.TestCase):
    def test_every_editable_stage_has_reflection_symmetric_geometry(self):
        for name in stages.BUILDERS.keys() - {"workbench-night"}:
            stage = layout(name)
            for material, faces in stage.parts.items():
                with self.subTest(stage=name, material=material):
                    points = xyz(row for face in faces for row in face.reshape(-1, 8))
                    self.assertEqual(points, reflected(points))
            with self.subTest(stage=name, data="surface and launch pads"):
                build = xyz((x, y, z) for polygon, z in stage.surface["parts"] for x, y in polygon)
                walks = xyz((x, y, z) for polygon, z, _, _ in stage.walks for x, y in polygon)
                self.assertEqual(build, reflected(build))
                self.assertEqual(walks, reflected(walks))
                for key in ("center", "landing"):
                    points = xyz(p[key] for p in stage.pads)
                    self.assertEqual(points, reflected(points))

    def test_large_layouts_have_an_empty_full_size_deck(self):
        for name, size in LARGE.items():
            with self.subTest(stage=name):
                stage = layout(name)
                (polygon, z), = stage.surface["parts"]
                x, y = zip(*polygon)
                self.assertEqual((max(x) - min(x), max(y) - min(y)), size)
                self.assertTrue(stage.surface_walkable)
                self.assertTrue(z >= 0)
                self.assertFalse(any(face[..., 2].min() > z and
                                     abs(face[..., 0]).max() < size[0] / 2 and abs(face[..., 1]).max() < size[1] / 2
                                     for faces in stage.parts.values() for face in faces if face[..., 2].max() < z + 12))

    def test_no_preset_bakes_in_seats_or_launchers(self):
        for name in stages.BUILDERS:
            with self.subTest(stage=name):
                stage = layout(name)
                self.assertEqual(stage.pads, [])
                self.assertFalse({"pad", "pad_rim"} & stage.parts.keys())
                if name not in {"pool", "round-pool", "bathroom"}:
                    self.assertFalse(stage.walks)

    def test_night_workbench_retains_the_cast_deck(self):
        stage = layout("workbench-night")
        self.assertEqual(stage.boundary, "fall")
        (polygon, z), = stage.surface["parts"]
        self.assertEqual(z, 45)
        self.assertEqual(set(polygon), {(-45, -22.5), (-45, 22.5), (45, -22.5), (45, 22.5)})
        self.assertEqual(stage.hazards, [{"min": [-85, -65, -20], "max": [85, 65, .65], "damage": 9999}])
        self.assertTrue(any(key.startswith("prop:desk_lamp_arm_01") for key in stage.parts))

    def test_towns_remove_the_detached_rim_assets(self):
        for name in ("model-town", "octagon-town", "factory-yard"):
            with self.subTest(stage=name), patch.object(Stage, "prop", autospec=True) as prop:
                stage = layout(name)
                prop.assert_not_called()
                self.assertFalse({"shed", "silo", "stack"} & stage.parts.keys())


if __name__ == "__main__":
    unittest.main()

