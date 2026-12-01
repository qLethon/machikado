"""Import a Builder file using only the map's dependency subset."""
import json
import shutil
import tempfile
import unittest
from pathlib import Path

from bake_district import bake

CATALOG = Path(__file__).resolve().parents[2] / "Content/District"


class ImportDependencies(unittest.TestCase):
    def test_unused_catalog_assets_are_not_required_or_copied(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            sparse = root / "catalog"
            stage = Path("Stages/depot-plaza")
            prop = Path("Props/desk-kit-tool-large")
            shutil.copytree(CATALOG / stage, sparse / stage)
            asset = sparse / prop
            shutil.copytree(CATALOG / prop / "Facades", asset / "Facades")
            shutil.copyfile(CATALOG / prop / "prop.mesh", asset / "prop.mesh")
            source = root / "import.mapwar.json"
            source.write_text(json.dumps({
                "version": 1, "stage": stage.name,
                "items": [{"kind": "prop", "prop": prop.name,
                           "position": [x, 0, 0], "yaw_rad": 0, "reflected": False}
                          for x in (8, 14)]
            }), encoding="utf-8")
            full, limited = root / "full", root / "limited"
            bake(source, full, CATALOG)
            bake(source, limited, sparse)
            expected = {p.relative_to(full): p.read_bytes() for p in full.rglob("*") if p.is_file()}
            result = {p.relative_to(limited): p.read_bytes() for p in limited.rglob("*") if p.is_file()}
            self.assertEqual(expected, result)
            self.assertEqual(len(list((limited / "Facades").glob("*.jpg"))),
                             len(list((sparse / stage / "Facades").glob("*.jpg"))) +
                             len(list((asset / "Facades").glob("*.jpg"))))
            for name in ("Stages", "Props"):
                self.assertFalse((limited / name).exists())


if __name__ == "__main__":
    unittest.main()
