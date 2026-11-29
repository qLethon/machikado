# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "pillow", "requests", "lxml", "scipy", "mapbox-earcut"]
# ///
"""Check that generated facade textures retain the original pixels and UV coverage."""

from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import sys
import struct
import unittest

import numpy as np
from lxml import etree
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from district_sources import Location, distinct_building_files
from survey_buildings import GID, HREF, build, building_geometry, door_linings, make_atlases, metric_rings, ring_uvs, texture_fragments
from audit_facades import FacadeAudit


class DistrictPhotoTest(unittest.TestCase):
    def test_audit_distinguishes_source_density_from_conversion_error(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            source = SimpleNamespace(folder=folder)
            photo = Image.new("RGB",(4096,256),(29,34,7))
            photo.save(folder/"photo.png")
            xyz = np.array([[0,0,0],[10,0,0],[0,0,2.]])
            uv = np.array([[.59981,.25],[.59991,.25],[.59981,.75]])
            packed = np.column_stack([xyz,uv[:,0],1-uv[:,1],np.tile([0,-1,0],(3,1))]).astype("<f4")
            for dx, valid in [(0., True),(.01, False)]:
                data = packed.copy()
                data[:,3] += dx
                # Use distinct files so a previous mapping may remain open on Windows.
                pin = folder/str(valid)
                pin.mkdir()
                (pin/"Facades").mkdir()
                photo.save(pin/"Facades/Kannai_0.png")
                (pin/"district.mesh").write_bytes(struct.pack("<4sII",b"MW04",1,3)+data.tobytes())
                audit = FacadeAudit(pin,None,None,0)
                audit.face("building","face",source,("photo.png",),{"photo.png":(0,0,0,1,1)},pin/"Facades",True)
                audit.photo(0,0,xyz,uv)
                self.assertEqual(audit.write(pin/"report.csv"),valid)
                self.assertAlmostEqual(audit.row["source_h_px_m"],.04096,places=5)
                self.assertAlmostEqual(audit.row["source_v_px_m"],64.,places=5)
                if valid:
                    self.assertGreater(audit.row["previous_gpu_error_px"],.3)
                    self.assertLess(audit.row["split_gpu_error_px"],.001)
                del audit

    def test_texture_vertices_are_matched_per_ring(self):
        loops = [etree.Element("LinearRing") for _ in range(2)]
        for loop, name in zip(loops,("outer","hole")):
            loop.set(GID,name)
        target = etree.fromstring(b'<target><textureCoordinates ring="#hole">0 0 1 0 0 1 0 0</textureCoordinates>'
                                  b'<textureCoordinates ring="#outer">0 0 1 0 1 1 0 1</textureCoordinates></target>')
        rings = [np.zeros((4,3)),np.zeros((3,3))]
        self.assertEqual(ring_uvs(target,loops,rings).shape,(7,2))
        # Equal total length can still assign an exterior corner to a hole.
        target[0].text = "0 0 1 0 1 1 0 1 0 0"
        target[1].text = "0 0 1 0 0 1"
        self.assertIsNone(ring_uvs(target,loops,rings))

    def test_exterior_shell_openings_and_installations(self):
        building = etree.fromstring(b"""
          <Building>
            <lod1Solid><Polygon id="coarse"/></lod1Solid>
            <boundedBy><WallSurface>
              <lod3MultiSurface><Polygon id="wall"/></lod3MultiSurface>
              <opening><Door><lod3MultiSurface><Polygon id="door"/></lod3MultiSurface></Door></opening>
            </WallSurface></boundedBy>
            <boundedBy><GroundSurface><lod3MultiSurface><Polygon id="ground"/></lod3MultiSurface></GroundSurface></boundedBy>
            <outerBuildingInstallation><BuildingInstallation>
              <lod2Geometry><Polygon id="balcony"/></lod2Geometry>
            </BuildingInstallation></outerBuildingInstallation>
          </Building>""")
        lod, shell, ground = building_geometry(building)
        self.assertEqual(lod, 3)
        self.assertEqual({p.get("id") for p in shell}, {"wall", "door", "ground", "balcony"})
        self.assertEqual([p.get("id") for p in ground], ["ground"])

    def test_parts_keep_their_own_detail(self):
        building = etree.fromstring(b"""
          <Building><lod1Solid><Polygon id="aggregate"/></lod1Solid>
            <consistsOfBuildingPart><BuildingPart><lod2Solid><Polygon id="west"/></lod2Solid>
              <outerBuildingInstallation><BuildingInstallation><lod2Geometry><Polygon id="awning"/></lod2Geometry>
              </BuildingInstallation></outerBuildingInstallation>
            </BuildingPart></consistsOfBuildingPart>
            <consistsOfBuildingPart><BuildingPart><lod3Solid><Polygon id="east"/></lod3Solid></BuildingPart></consistsOfBuildingPart>
          </Building>""")
        _, shell, _ = building_geometry(building)
        self.assertEqual({p.get("id") for p in shell}, {"west", "awning", "east"})

    def test_indoor_rooms_and_doors_keep_separate_textured_sections(self):
        from shapely.geometry import box
        root = etree.Element("CityModel")
        building = etree.SubElement(root, "Building", {GID: "b"})
        part = etree.SubElement(etree.SubElement(building, "consistsOfBuildingPart"), "BuildingPart")
        room = etree.SubElement(root, "Room", {GID: "r"})
        etree.SubElement(part, "interiorRoom", {HREF: "#r"})
        wall = etree.SubElement(etree.SubElement(part, "boundedBy"), "WallSurface")
        window = etree.SubElement(etree.SubElement(wall, "opening"), "Window")
        door = etree.SubElement(etree.SubElement(wall, "opening"), "Door")
        floor = etree.SubElement(etree.SubElement(room, "boundedBy"), "FloorSurface")
        installation = etree.SubElement(etree.SubElement(part, "interiorBuildingInstallation"), "IntBuildingInstallation")
        closure = etree.SubElement(etree.SubElement(room, "boundedBy"), "ClosureSurface")

        def triangle(owner, property_name, name, z):
            face = etree.SubElement(etree.SubElement(owner, property_name), "Polygon", {GID:name})
            ring = etree.SubElement(etree.SubElement(face, "exterior"), "LinearRing", {GID:name + "-ring"})
            etree.SubElement(ring, "posList").text = f"35 139 {z} 35 139.00001 {z} 35.00001 139 {z} 35 139 {z}"

        triangle(wall, "lod4MultiSurface", "wall", 0)
        triangle(window, "lod4MultiSurface", "window", 1)
        triangle(door, "lod4MultiSurface", "door", 2)
        triangle(floor, "lod4MultiSurface", "floor", 3)
        triangle(installation, "lod4Geometry", "stairs", 4)
        triangle(closure, "lod4MultiSurface", "virtual", 5)
        solid = etree.SubElement(room, "lod4Solid")
        for name in ("floor", "virtual"):
            etree.SubElement(solid, "surfaceMember", {HREF:"#"+name})
        texture = etree.SubElement(root, "ParameterizedTexture")
        etree.SubElement(texture,"imageURI").text = "image.png"
        for name in ("wall", "floor", "door"):
            target = etree.SubElement(texture, "target", uri="#"+name)
            etree.SubElement(target, "textureCoordinates", ring="#"+name+"-ring").text = "0 0 1 0 0 1 0 0"

        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            path = folder/"rooms.gml"
            Image.new("RGB", (32,24), (255,70,40)).save(folder/"image.png")
            source = SimpleNamespace(folder=folder, local=lambda:path)
            inputs = [(box(-1,-1,1,1), 4., "b")]

            def convert():
                etree.ElementTree(root).write(path)
                groups = {"indoor_batches":[], "indoor_door_batches":[]}
                meshes, _, _, _ = build(source,inputs,lambda x,y:0.,Location(35,139),folder/"out",3,[],
                                        indoor_groups=groups)
                return groups, meshes

            groups, meshes = convert()
            roles = {}
            for slot, vertices in enumerate(meshes, 3):
                if len(vertices):
                    role = next((key for key, ids in groups.items() if slot in ids), "shell")
                    levels = np.rint(vertices[::3,2]+.06).astype(int).tolist()
                    roles.setdefault(role,[]).extend(levels)
                    if any(z in (0,2,3) for z in levels):
                        with Image.open(folder/"out"/f"Kannai_{slot}.png") as atlas:
                            self.assertEqual(atlas.getpixel((atlas.width//2,atlas.height//2)), (255,70,40))
            self.assertCountEqual(roles["shell"],[0,1])
            self.assertCountEqual(roles["indoor_batches"],[3,4])
            self.assertEqual(roles["indoor_door_batches"],[2])
            part.remove(part.find("interiorRoom"))
            no_rooms, _ = convert()
            self.assertFalse(any(no_rooms.values()), "A building without an indoor model retains its closed doors")

    def test_minimap_levels_follow_the_emitted_shell_parts_and_rooms(self):
        from shapely.geometry import box
        root = etree.Element("CityModel")
        keys = ["coarse", "exterior", "room", "mixed", "invalid", "indoor_only"]
        coarse, exterior, room, mixed, invalid, indoor_only = [etree.SubElement(root, "Building", {GID:k}) for k in keys]

        def surface(owner, lod, valid=True):
            poly = etree.SubElement(etree.SubElement(owner, f"lod{lod}MultiSurface"), "Polygon")
            ring = etree.SubElement(etree.SubElement(poly, "exterior"), "LinearRing")
            corner = "35.00001 139 0" if valid else "35 139.00002 0"
            etree.SubElement(ring, "posList").text = f"35 139 0 35 139.00001 0 {corner} 35 139 0"

        surface(coarse, 2)
        surface(exterior, 3)
        surface(room, 3)
        surface(etree.SubElement(etree.SubElement(room, "interiorRoom"), "Room"), 4)
        for level in (3, 4):
            part = etree.SubElement(etree.SubElement(mixed, "consistsOfBuildingPart"), "BuildingPart")
            surface(part, level, valid=(level == 3))
        surface(invalid, 4, valid=False)
        surface(etree.SubElement(etree.SubElement(indoor_only, "interiorRoom"), "Room"), 4)
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            path = folder / "levels.gml"
            etree.ElementTree(root).write(path)
            source = SimpleNamespace(folder=folder, local=lambda:path)
            features = {}
            inputs = [(box(-1,-1,1,1), 4., key) for key in keys]
            build(source, inputs, lambda x,y:0., Location(35,139), folder, 0, [],
                  indoor_groups={"indoor_batches":[], "indoor_door_batches":[]}, minimap_buildings=features)
            self.assertEqual({k:lod for k,(lod,_) in features.items()},
                             {"exterior":3, "room":4, "mixed":3, "indoor_only":4})
            self.assertTrue(all(triangles for _,triangles in features.values()))

    def test_minimap_lod_overlay_preserves_courtyards_north_and_priority(self):
        from shapely.geometry import Polygon, box
        from build_geometry import pix
        from district_generator import minimap_building_mask, minimap_lod_overlay
        from survey_buildings import triangulate
        court = box(-50, 50, 50, 100)
        outer = box(-90, 20, 90, 125)
        ring = Polygon(outer.exterior.coords, [court.exterior.coords])
        stand = box(-35, 60, -20, 75)
        wing = box(10, 60, 25, 75)
        low = box(-135, 35, -55, 80)
        # The land footprint and the measured elevated roof can be disjoint.
        wrong_footprint = box(120, 25, 150, 65)
        rings = [np.column_stack([xy, np.zeros(len(xy))]) for xy in
                 (np.array(r.coords[:-1]) for r in (ring.exterior, *ring.interiors))]
        xyz, indices, _ = triangulate(rings)
        roof = [xyz[indices, :2].reshape(-1, 3, 2)]
        ring_mask = minimap_building_mask([wrong_footprint], roof, 1000)
        def fallback(shape):
            return minimap_building_mask([shape], [], 1000)

        image = minimap_lod_overlay({3:[fallback(low), fallback(stand)],
                                     4:[fallback(wing), ring_mask]}, 1000)

        def pixel(x,y):
            return image.getpixel(tuple(map(int,pix(x,y,1000))))

        blue, purple = (57,120,186,255), (179,64,131,255)
        self.assertEqual(pixel(-110,55), blue)
        self.assertEqual(pixel(-70,55), purple)  # Overlapping LOD3 and LOD4.
        self.assertEqual(pixel(-27,68), blue)    # Courtyard over a LOD3 wing.
        self.assertEqual(pixel(18,68), purple)   # Separate wing at the same LOD.
        self.assertEqual(pixel(0,80)[3], 0)
        self.assertEqual(pixel(-70,-55)[3], 0)
        self.assertEqual(pixel(130,45)[3], 0)  # The outdated footprint stays clear.
        self.assertIsNone(minimap_lod_overlay({3:[],4:[]}, 1000).getbbox())

    def test_door_linings_match_a_complete_leaf_in_the_same_wall(self):
        location = Location(35,139)

        def panel(x0,x1,z0,z1,depth):
            poly = etree.Element("Polygon")
            ring = etree.SubElement(etree.SubElement(poly,"exterior"),"LinearRing")
            coords = [(x0,z0),(x1,z0),(x1,z1),(x0,z1),(x0,z0)]
            etree.SubElement(ring,"posList").text = " ".join(
                f"{35+depth/110950:.12f} {139+x/location.lon_scale:.12f} {z}" for x,z in coords)
            return poly

        door = panel(0,2,0,2.2,0)
        lower = panel(-.01,2.01,.06,.4,.30)
        upper = panel(-.01,2.01,.4,2.24,.30)
        wider_wall = panel(-1,3,0,3,.30)
        remote_wall = panel(0,2,0,2.2,1.3)
        jamb = panel(2.01,2.4,0,2.2,.30)
        self.assertEqual(door_linings([[door]],[lower,upper,wider_wall,remote_wall,jamb],location), {lower,upper})
        self.assertEqual(door_linings([[door]],[lower],location), set())

    def test_incomplete_room_rings_are_skipped_without_filling_holes(self):
        location = Location(35,139)
        poly = etree.Element("Polygon")
        etree.SubElement(poly, "exterior", {HREF: "#outline"})
        outline = etree.fromstring(b"<LinearRing><pos>35 139 0</pos><pos>35 139.001 0</pos>"
                                   b"<pos>35.001 139 0</pos><pos>35 139 0</pos></LinearRing>")
        ids = {"outline": outline}
        loops, rings = metric_rings(poly, location, ids)
        self.assertEqual(loops, [outline])
        self.assertEqual(rings[0].shape, (3,3))
        interior = etree.SubElement(poly, "interior")
        self.assertEqual(metric_rings(poly, location, ids), ([],[]))
        pos = etree.SubElement(etree.SubElement(interior, "LinearRing"), "posList")
        for bad in (" ", "35 139", "35 139 0 35 139 0 NaN 139 0", "bad coordinates"):
            pos.text = bad
            self.assertEqual(metric_rings(poly, location, ids), ([],[]))
        self.assertEqual(door_linings([[poly]], [etree.Element("Polygon")], location, ids), set())

    def test_overlapping_publishers(self):
        with TemporaryDirectory() as tmp:
            sources = []
            for i, data in enumerate((b"tile A", b"tile A", b"tile B")):
                p = Path(tmp) / str(i) / "mesh.gml"
                p.parent.mkdir()
                p.write_bytes(data)
                sources.append(SimpleNamespace(cache_path=p, local=lambda p=p: p))
            self.assertEqual(list(distinct_building_files(sources)), [sources[0], sources[2]])

    def test_texture_edges_keep_the_mapping_inside_the_photo(self):
        triangle = np.array([[-.5, 0, 0, -.5, 0], [1.5, 0, 0, 1.5, 0], [.5, 1, 0, .5, 1]])
        for mode in ("none", "border", "clamp", "wrap", "mirror"):
            with self.subTest(mode=mode):
                area = covered_area = 0.
                for face, covered in texture_fragments(triangle.copy(), mode):
                    a, b, c = face[:, :3]
                    fragment_area = np.cross(b-a, c-a)[2] / 2
                    self.assertGreater(fragment_area, 0)
                    area += fragment_area
                    if covered:
                        covered_area += fragment_area
                        self.assertTrue(np.all((face[:, 3:] >= 0) & (face[:, 3:] <= 1)))
                        if mode in ("none", "border"):
                            np.testing.assert_allclose(face[:, 3:], face[:, :2])
                self.assertAlmostEqual(area, 1.)
                self.assertAlmostEqual(covered_area, .75 if mode in ("none", "border") else 1.)

    def test_native_resolution_and_pixels(self):
        with TemporaryDirectory() as tmp:
            originals = Path(tmp)
            output = originals / "Facades"
            sizes = {"large.jpg": (4096, 128), "windows.jpg": (1024, 256), "brick.png": (91, 47)}
            rng = np.random.default_rng(7)
            for name, (width, height) in sizes.items():
                pixels = rng.integers(0, 256, (height, width, 3), dtype=np.uint8)
                Image.fromarray(pixels).save(originals / name)

            placements = make_atlases(set(sizes), SimpleNamespace(folder=originals), output, 0)
            for name, (width, height) in sizes.items():
                with self.subTest(photo=name):
                    slot, u, v, du, dv = placements[name]
                    path, = output.glob(f"Kannai_{slot}.*")
                    if name == "large.jpg":
                        self.assertEqual(path.read_bytes(), (originals / name).read_bytes())
                    with Image.open(path) as texture, Image.open(originals / name) as original:
                        self.assertEqual((round(du * texture.width), round(dv * texture.height)), (width, height))
                        x, y = round(u * texture.width), round(v * texture.height)
                        patch = texture.crop((x, y, x + width, y + height))
                        self.assertEqual(patch.convert("RGB").tobytes(), original.convert("RGB").tobytes())


if __name__ == "__main__":
    unittest.main()
