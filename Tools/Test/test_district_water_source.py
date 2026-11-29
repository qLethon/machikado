# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "requests", "lxml", "shapely>=2", "scipy", "pillow", "mapbox-vector-tile>=2,<3"]
# ///
"""Exercise precedence, underground channels and survey heights with local GIS fixtures."""

import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch

import shapely
import mapbox_vector_tile
from shapely.geometry import LineString, Point, Polygon, box

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from district_sources import Location
from district_water import water_features, waterway_width
import district_tiles


class WaterSourcesTest(unittest.TestCase):
    location = Location(35., 139.)
    clip = box(-20, -20, 20, 20)

    def test_mapped_banks_protect_islands_and_only_unmapped_channels_gain_width(self):
        bank = Polygon([(-5,-3),(5,-3),(5,3),(-5,3)], [[(-1,-1),(1,-1),(1,1),(-1,1)]])
        stream = LineString([(-25, 0), (25, 0)])
        water, sources = water_features(self.location, [], {"water": [(bank, 0, "bank")],
            "waterway": [(stream, 8., "river")]}, self.clip)
        wet = shapely.union_all([p for p, _, _ in water])
        self.assertFalse(wet.covers(Point(0, 0)))  # Real island in the middle of the centreline
        self.assertFalse(wet.covers(Point(0, 3.5)))  # Narrow mapped bank wins over estimated width
        self.assertTrue(wet.covers(Point(15, 3.5)))
        self.assertEqual(wet.bounds, (-20., -4., 20., 4.))
        self.assertAlmostEqual(wet.area, sum(p.area for p, _, _ in water))
        self.assertEqual(len(sources), 2)

    def test_only_open_waterways_get_fallback_width(self):
        self.assertTrue(waterway_width({"class": "stream"}) > 0)
        self.assertEqual(waterway_width({"class": "river", "width": "17.5"}), 17.5)
        self.assertIsNone(waterway_width({"class": "river", "brunnel": "tunnel"}))
        self.assertIsNone(waterway_width({"class": "drain", "covered": "yes"}))
        self.assertIsNone(waterway_width({"class": "stream", "intermittent": 1}))
        self.assertIsNone(waterway_width({"class": "road"}))
        self.assertEqual(water_features(self.location, [], {}, self.clip), ([], []))

    def test_reindexed_tile_supplies_real_bridge_and_unbuffered_road_axes(self):
        def feature(ident, kind, y):
            return {"id": ident, "geometry": LineString([(1000,y),(3000,y)]),
                    "properties": {"class": "minor", "brunnel": kind}}
        layer = {"name": "transportation", "features": [feature(1,"bridge",2000), feature(2,"",2100),
                                                        feature(3,"tunnel",2200)]}
        with TemporaryDirectory() as tmp, patch.object(district_tiles, "CACHE", Path(tmp)):
            folder = Path(tmp) / "openfreemap" / "mock" / "14" / "0"
            folder.mkdir(parents=True)
            (folder / "0-v4.sqlite").write_bytes(b"old bridge-blind index")
            (folder / "0.pbf").write_bytes(mapbox_vector_tile.encode(layer, default_options={"y_coord_down": True}))
            with patch.object(district_tiles, "tile_template", return_value="https://example.test/mock/{z}/{x}/{y}.pbf"), \
                 patch.object(district_tiles, "tile_range", return_value=(.5,.5,400.,400.,[(0,0)])):
                data = district_tiles.features(self.location, 120)
            self.assertTrue((folder / "0-v5.sqlite").is_file())
        self.assertEqual({k for _,_,k in data["transportation"]}, {"1", "2"})
        self.assertEqual([k for _,_,k in data["bridge"]], ["1"])
        self.assertEqual({k for _,_,k in data["road_centerline"]}, {"1", "2"})
        for line, width, ident in data["road_centerline"]:
            self.assertEqual(line.geom_type, "LineString")
            self.assertEqual(width, 6)
            self.assertGreater(line.length, 190)
            deck = next(p for p,_,k in data["transportation"] if k == ident)
            self.assertTrue(deck.covers(line))

    def test_overlapping_survey_faces_do_not_stack_water_levels(self):
        faces = [(box(-4,-2,2,2), (0,0,3), "one"), (box(-2,-2,4,2), (0,0,4), "two")]
        with patch("district_water._read_survey", return_value=faces):
            waters, _ = water_features(self.location, [SimpleNamespace(url="survey")], {}, self.clip)
        self.assertEqual(sum(p.area for p, _, _ in waters), 32)
        self.assertEqual([plane for p,plane,_ in waters if p.contains(Point(0,0))], [(0,0,3)])

    def test_plateau_surface_keeps_its_height_plane_and_island(self):
        outer, inner = box(-8,-5,8,5), box(-2,-1,2,1)
        def ring(polygon):
            return " ".join(f"{self.location.lat+y/110950:.13f} {self.location.lon+x/self.location.lon_scale:.13f} "
                            f"{12+.1*x+.03*y:.8f}" for x,y in polygon.exterior.coords)
        xml = f"""<city xmlns:gml="http://www.opengis.net/gml" xmlns:wtr="urn:water"><wtr:WaterBody gml:id="river">
        <wtr:lod1MultiSurface><gml:MultiSurface><gml:surfaceMember><gml:Polygon>
        <gml:exterior><gml:LinearRing><gml:posList>{ring(outer)}</gml:posList></gml:LinearRing></gml:exterior>
        <gml:interior><gml:LinearRing><gml:posList>{ring(inner)}</gml:posList></gml:LinearRing></gml:interior>
        </gml:Polygon></gml:surfaceMember></gml:MultiSurface></wtr:lod1MultiSurface></wtr:WaterBody></city>"""
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            path = folder / "wtr.gml"
            path.write_text(xml)
            source = SimpleNamespace(folder=folder, local=lambda: path, url="https://example.test/wtr.gml")
            water, sources = water_features(self.location, [source], {"water": [(outer, 0, "osm")]}, self.clip)
            self.assertEqual(sources, [source.url])
            self.assertEqual(len(water), 1)
            footprint, (a,b,c), name = water[0]
            self.assertEqual(name, "river")
            self.assertFalse(footprint.covers(Point(0,0)))
            self.assertAlmostEqual(footprint.area, outer.area-inner.area, places=5)
            self.assertAlmostEqual(5*a + 2*b + c, 12.56, places=7)
            path.unlink()
            self.assertEqual(water, water_features(self.location, [source], {}, self.clip)[0])


if __name__ == "__main__":
    unittest.main()
