"""Check shipped sockets against the nominal Kenney rail dimensions."""
import json
import math
import unittest
from pathlib import Path

PROPS = Path(__file__).resolve().parents[2] / "Content/District/Props"
PREFIX = "kenney-toy-car-kit-track-"


class RailSocketTest(unittest.TestCase):
    def test_socket_catalog_covers_parts_with_real_connectors(self):
        sockets = json.loads((PROPS / "rail-sockets.json").read_text(encoding="utf-8"))
        self.assertEqual(len(sockets), 40)
        for key, rail in sockets.items():
            with self.subTest(rail=key):
                name = key.removeprefix(PREFIX)
                self.assertEqual(rail["width"], name.split("-")[0])
                self.assertEqual(len(rail["sockets"]), 1 if "-cap-" in name else 2)
                for socket in rail["sockets"]:
                    outward, up = socket["out"], socket["up"]
                    self.assertAlmostEqual(math.hypot(*outward), 1, places=5)
                    self.assertAlmostEqual(math.hypot(*up), 1, places=5)
                    self.assertAlmostEqual(sum(a*b for a, b in zip(outward, up, strict=True)), 0, places=5)
        for width in ("narrow", "wide"):
            straight = sockets[f"{PREFIX}{width}-straight"]["sockets"]
            self.assertAlmostEqual(math.dist(straight[0]["position"], straight[1]["position"]), 7.5*4/4.4, places=4)
            ramp = sockets[f"{PREFIX}{width}-corner-large-ramp"]["sockets"]
            self.assertAlmostEqual(abs(ramp[0]["position"][2]-ramp[1]["position"][2]), 7.5/4.4, places=4)
        self.assertNotIn(f"{PREFIX}narrow", sockets)
        self.assertNotIn("kenney-toy-car-kit-supports", sockets)
