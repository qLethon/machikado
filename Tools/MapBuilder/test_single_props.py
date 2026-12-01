import json
import unittest
from pathlib import Path


class SinglePropTest(unittest.TestCase):
    def test_downloaded_sets_are_hidden_and_components_are_individually_placeable(self):
        catalog = Path(__file__).resolve().parents[2] / "Content/District/Props"
        items = json.loads((catalog / "props.json").read_text(encoding="utf-8"))["props"]
        for parent, count in {
            "stationery_supplies": 9, "chess_set": 13, "book_encyclopedia_set_01": 20,
            "tea_set_01": 8, "binder_notebook": 2, "throw_pillows_01": 2,
        }.items():
            with self.subTest(parent=parent):
                self.assertTrue(items[parent]["catalog_hidden"])
                self.assertTrue((catalog / parent / "prop.mesh").is_file())
                parts = {key: data for key, data in items.items() if data.get("split_from") == parent}
                self.assertEqual(len(parts), count)
                for key, data in parts.items():
                    self.assertFalse(data.get("catalog_hidden", False))
                    self.assertTrue(data["source_nodes"])
                    self.assertTrue(all(x > 0 for x in data["size_m"]))
                    self.assertTrue((catalog / key / "prop.mesh").is_file())
                    self.assertTrue((catalog / key / "icon.png").is_file())
        teapot = items["tea_set_01-teapot"]
        self.assertEqual(len(teapot["source_nodes"]), 2)  # Lid remains on the object.
