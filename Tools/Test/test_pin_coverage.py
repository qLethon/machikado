# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "shapely>=2", "pillow", "lxml", "requests", "mapbox-earcut", "mapbox-vector-tile>=2,<3", "moderngl"]
# ///
"""Check which surfaces the pin's 500 m survey labels as photographic facades."""

from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from build_geometry import pix
from district_generator import CLIP, survey_features
from district_sources import Location
from pin_coverage import SIZE, building_layers


class PinCoverageTest(unittest.TestCase):
    def test_lod4_only_room_floors_select_a_single_footprint(self):
        location = Location(35., 139.)
        def floor(z):
            xy = [(0, 0), (10, 0), (10, 10), (0, 10), (0, 0)]
            coords = " ".join(f"{location.lat+y/110950:.14f} {location.lon+x/location.lon_scale:.14f} {z}" for x,y in xy)
            return f"""<boundedBy><FloorSurface><lod4MultiSurface><MultiSurface><surfaceMember><Polygon>
                <exterior><LinearRing><posList>{coords}</posList></LinearRing></exterior>
                </Polygon></surfaceMember></MultiSurface></lod4MultiSurface></FloorSurface></boundedBy>"""
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "indoor.gml"
            path.write_text('<CityModel xmlns:gml="http://www.opengis.net/gml"><Building gml:id="hall">'
                            '<interiorRoom><Room>' + floor(0) + floor(3) + '</Room></interiorRoom></Building></CityModel>')
            footprints = list(survey_features(SimpleNamespace(local=lambda: path), location, "bldg", CLIP))
            self.assertEqual(len(footprints), 1)
            polygon, _, building_id = footprints[0]
            self.assertEqual(building_id, "hall")
            self.assertAlmostEqual(polygon.area, 100., places=5)

    def test_only_real_wall_mappings_mark_the_footprint(self):
        footprint = "34.999 138.999 1 34.999 139.001 1 35.001 139.001 1 35.001 138.999 1 34.999 138.999 1"
        courtyard = "34.9997 138.9997 1 35.0003 138.9997 1 35.0003 139.0003 1 34.9997 139.0003 1 34.9997 138.9997 1"
        wall = "34.999 138.999 1 34.999 139.001 1 34.999 139.001 16 34.999 138.999 16 34.999 138.999 1"
        steep_roof = "34.999 138.999 1 34.999 139.001 1 34.99901 139.001 16 34.99901 138.999 16 34.999 138.999 1"
        uv = "0 0 1 0 1 1 0 1 0 0"
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "building.gml"
            source = SimpleNamespace(cache_path=path, local=lambda: path)
            for label, surface, xyz, coords, provenance, expected in (
                ("wall photo", "WallSurface", wall, uv, "1", 1),
                ("steep roof photo", "RoofSurface", steep_roof, uv, "1", 0),
                ("photo outside its image", "WallSurface", wall, "2 2 3 2 3 3 2 3 2 2", "1", 0),
                ("zero area UV", "WallSurface", wall, "0 0 0 0 0 0 0 0 0 0", "1", 0),
                ("synthetic texture", "WallSurface", wall, uv, "5", 0),
            ):
                with self.subTest(label=label):
                    path.write_text(f"""<CityModel xmlns:gml="http://www.opengis.net/gml">
                        <Building gml:id="b">
                          <lod0FootPrint><MultiSurface><Polygon>
                           <exterior><LinearRing><posList>{footprint}</posList></LinearRing></exterior>
                           <interior><LinearRing><posList>{courtyard}</posList></LinearRing></interior>
                          </Polygon></MultiSurface></lod0FootPrint>
                          <boundedBy><{surface}><lod2MultiSurface><MultiSurface><Polygon gml:id="face">
                            <exterior><LinearRing gml:id="ring"><posList>{xyz}</posList></LinearRing></exterior>
                          </Polygon></MultiSurface></lod2MultiSurface></{surface}></boundedBy>
                          <bldgDataQualityAttribute><DataQualityAttribute>
                            <appearanceSrcDescLod2>{provenance}</appearanceSrcDescLod2>
                          </DataQualityAttribute></bldgDataQualityAttribute>
                        </Building>
                        <ParameterizedTexture><imageURI>survey.jpg</imageURI><target uri="#face">
                         <TexCoordList><textureCoordinates ring="#ring">{coords}</textureCoordinates></TexCoordList>
                        </target></ParameterizedTexture></CityModel>""", encoding="utf-8")
                    shape, photo, lod2, lod3, photographed = building_layers(Location(35, 139), [source])
                    self.assertEqual((lod2, lod3, photographed), (1, 0, expected))
                    self.assertEqual((shape.getpixel((155, 128)), photo.getpixel((155, 128))), (85, expected*255))
                    self.assertEqual((shape.getpixel((128, 128)), photo.getpixel((128, 128))), (0, 0))

    def test_separate_highest_lod_footprints_and_keep_overlapping_pixels(self):
        location = Location(35, 139)

        def building(key, levels, left, right, photo=False):
            ring = " ".join(f"{location.lat + y/110950} {location.lon + x/location.lon_scale} 10"
                            for x, y in ((left, -30), (right, -30), (right, 30), (left, 30), (left, -30)))
            poly = f"<MultiSurface><Polygon><exterior><LinearRing><posList>{ring}</posList></LinearRing></exterior></Polygon></MultiSurface>"
            shells = "".join(f"<lod{lod}MultiSurface>{poly}</lod{lod}MultiSurface>" for lod in levels)
            shell = f"<boundedBy><RoofSurface>{shells}</RoofSurface></boundedBy>"
            appearance = ""
            if photo:
                wall = " ".join(f"{location.lat} {location.lon + x/location.lon_scale} {z}"
                                for x, z in ((left, 0), (right, 0), (right, 10), (left, 10), (left, 0)))
                level = max(levels)
                shell += f"""<boundedBy><WallSurface><lod{level}MultiSurface><MultiSurface><Polygon gml:id="face_{key}">
                    <exterior><LinearRing gml:id="ring_{key}"><posList>{wall}</posList></LinearRing></exterior>
                    </Polygon></MultiSurface></lod{level}MultiSurface></WallSurface></boundedBy>"""
                appearance = f"""<ParameterizedTexture><imageURI>wall.jpg</imageURI><target uri="#face_{key}">
                    <TexCoordList><textureCoordinates ring="#ring_{key}">0 0 1 0 1 1 0 1 0 0</textureCoordinates>
                    </TexCoordList></target></ParameterizedTexture>"""
            return f'<Building gml:id="{key}"><lod0FootPrint>{poly}</lod0FootPrint>{shell}</Building>{appearance}'

        with TemporaryDirectory() as tmp:
            primary = Path(tmp) / "primary.gml"
            neighbour = Path(tmp) / "neighbour.gml"
            for path, data in ((primary, [("lod2", [2], -100, -20, True), ("lod3", [2, 3], -60, 60, True),
                                          ("lod4", [4], 90, 150), ("lod1", [1], 170, 210)]),
                               (neighbour, [("lod3", [2], -60, 60, True), ("lod2", [3], -220, -160, True),
                                            ("lod4", [2], 150, 170)])):
                path.write_text('<CityModel xmlns:gml="http://www.opengis.net/gml">' +
                                "".join(building(*feature) for feature in data) + '</CityModel>', encoding="utf-8")
            sources = [SimpleNamespace(cache_path=path, local=lambda path=path: path) for path in (primary, neighbour)]
            for order in (sources, sources[::-1]):
                shape, photo, lod2, lod3, photos = building_layers(location, order)
                self.assertEqual((lod2, lod3, photos), (2, 3, 3))
                for x, expected, wall in ((-180, 170, 255), (-80, 85, 255), (-40, 255, 255),
                                          (0, 170, 255), (120, 170, 0), (160, 85, 0), (190, 0, 0)):
                    pixel = tuple(map(int, pix(x, 0, SIZE)))
                    self.assertEqual((shape.getpixel(pixel), photo.getpixel(pixel)), (expected, wall))


if __name__ == "__main__":
    unittest.main()
