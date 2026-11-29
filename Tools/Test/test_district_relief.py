# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "lxml", "requests", "pillow", "shapely>=2", "moderngl", "scipy", "mapbox-earcut"]
# ///
"""Exercise pin elevation, street geometry and point-only fallback without a network connection."""

import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch

import numpy as np
from PIL import Image
from shapely.geometry import box

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import street_points
import survey_buildings
import survey_pavement
import survey_terrain
import survey_trees
from build_geometry import terrain_mesh
from district_sources import Location


class DistrictReliefTest(unittest.TestCase):
    location = Location(35., 139.)

    def coords(self, xyz):
        return " ".join(f"{self.location.lat+y/110950:.14f} {self.location.lon+x/self.location.lon_scale:.14f} {z}"
                        for x, y, z in xyz)

    def test_pavement_direction_material_and_photo_priority(self):
        walk = np.array([[-210.,-20],[-10,-20],[-10,20],[-210,20]])
        vertical = walk[:,::-1]+[100,0]
        concrete = walk+[0,100]
        areas = [(2,[walk],"4000",None),(2,[vertical],"4000",None),(2,[concrete],"2000",(157,121,99))]
        def px(x,y):
            return int(x+250),int(250-y)
        photo = Image.new("RGB",(500,500),(9,39,81))
        coverage = Image.new("L",photo.size)
        coverage.paste(255,(100,240,140,266))
        street, detail = survey_pavement.apply(Image.new("RGB",photo.size), areas, [], (photo,coverage))
        self.assertEqual(street.getpixel((120,250)),(9,39,81))
        self.assertEqual(detail.getpixel((120,250))[1],0)
        self.assertEqual(street.getpixel(px(-90,100)),(157,121,99))
        self.assertEqual(detail.getpixel(px(-90,100))[1],0)
        self.assertEqual(detail.getpixel(px(-60,0))[:2],(0,255))
        self.assertAlmostEqual(detail.getpixel(px(100,-85))[0],188,delta=1)
        stripe = np.array([[-145.,-4],[-143,-4],[-143,4],[-145,4]])
        crossing, _ = survey_pavement.apply(Image.new("RGB",photo.size),areas,[(6,[stripe],None)],(photo,coverage))
        self.assertGreater(crossing.getpixel(px(-144,0))[0],165)
        self.assertEqual(crossing.getpixel(px(-140,0)), photo.getpixel(px(-140,0)))

    def test_tactile_direction_requires_source_evidence(self):
        from lxml import etree
        ring = self.coords([(0,0,1),(2,0,1),(2,1,1),(0,0,1)])
        line = self.coords([(0,0,1),(2,0,1)])
        feature = etree.fromstring(f"<CityFurniture><name>線状ブロック</name><lod3Geometry><Polygon>"
            f"<exterior><LinearRing><posList>{ring}</posList></LinearRing></exterior></Polygon></lod3Geometry>"
            "</CityFurniture>")
        def item():
            return next(survey_pavement.markings(feature,"8150",self.location))
        self.assertEqual(item()[0],9)
        feature.append(etree.fromstring(f"<lod0Geometry><LineString><posList>{line}</posList></LineString></lod0Geometry>"))
        self.assertEqual(item()[0],10)
        feature.find("name").text = "点状ブロック"
        self.assertEqual(item()[0],11)

    def test_native_road_photo_shares_the_sloping_contact_surface(self):
        ring = self.coords([(-1,-1,0),(2,-1,0),(-1,2,0),(-1,-1,0)])
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            image = Image.new("RGB",(23,17),(99,207,128))
            image.save(root/"road.png")
            gml = root/"road.gml"
            gml.write_text(f'<CityModel xmlns:gml="http://www.opengis.net/gml"><Road><TrafficArea><function>2000</function>'
                f'<lod2MultiSurface><Polygon gml:id="p"><exterior><LinearRing gml:id="r"><posList>{ring}</posList>'
                '</LinearRing></exterior></Polygon></lod2MultiSurface></TrafficArea></Road>'
                '<ParameterizedTexture><imageURI>road.png</imageURI><target uri="#p"><textureCoordinates ring="#r">'
                '0 0 1 0 0 1 0 0</textureCoordinates></target></ParameterizedTexture></CityModel>')
            sources = []
            survey_pavement.read([SimpleNamespace(local=lambda:gml, folder=root)], self.location, [], sources)
            base = survey_pavement.street_vertices(np.array([[[-1,-1,4],[3,-1,8],[-1,3,4]]],dtype=float))
            street, sheets, n = survey_pavement.road_photos(base,sources,self.location,root/"atlas",0,0)
            self.assertGreater(n,0)
            self.assertTrue(np.any(street[:,3]==-2))
            drawn = sheets[1]
            np.testing.assert_allclose(drawn[:,2],drawn[:,0]+5,atol=1e-5)
            np.testing.assert_allclose(drawn[:,3], (4+23*(drawn[:,0]+1)/3)/31,atol=1e-6)
            tri = street.reshape(-1,3,8)
            areas = np.cross(tri[:,1,:3]-tri[:,0,:3],tri[:,2,:3]-tri[:,0,:3])[:,2]/2
            self.assertTrue((areas>0).all())
            self.assertAlmostEqual(areas.sum(),8.)

    def test_measured_curb_and_lowered_crossing_replace_terrain(self):
        import shapely
        # The boundary is inside a single two-metre DEM cell. The sidewalk slopes
        # down to road level toward its far end, with a vertical face at the curb.
        def area(code, name, corners):
            ring = self.coords([*corners, corners[0]])
            return f"<TrafficArea><function>{code}</function><lod3MultiSurface><Polygon id='{name}'>" \
                   f"<exterior><LinearRing><posList>{ring}</posList></LinearRing></exterior></Polygon>" \
                   "</lod3MultiSurface></TrafficArea>"
        xml = area(1010,"road",[(-3,-3,10),(.3,-3,10),(.3,3,10),(-3,3,10)])
        xml += area(2000,"walk",[(.3,-3,10.15),(3,-3,10.15),(3,3,10),(.3,3,10)])
        xml += area(2000,"curb",[(.3,-3,10),(.3,-3,10.15),(.3,3,10)])
        with TemporaryDirectory() as folder:
            path = Path(folder)/"roads.gml"
            path.write_text("<CityModel><Road>"+xml+"</Road></CityModel>")
            survey, areas = survey_pavement.read([SimpleNamespace(local=lambda:path)], self.location)
        self.assertEqual(len(areas),3)
        ground = np.full((250,250),10.4, dtype="<f4")
        base = terrain_mesh(ground)
        self.assertIs(survey_pavement.pavement_mesh(base, survey[:0], ground), base)
        mesh = survey_pavement.pavement_mesh(base,survey,ground).reshape(-1,3,8)
        self.assertTrue(np.any(abs(mesh[:,0,7]) < 1e-5))
        tops = mesh[mesh[:,0,7]>1e-5,:,:3].astype(float)
        index = shapely.STRtree(shapely.polygons(tops[:,:,:2]))
        for x,y,wanted in ((.25,-2.8,10),(.35,-2.8,10.145),(.35,2.8,10.005),(6,2,10.4)):
            hits = tops[index.query(shapely.Point(x,y),predicate="intersects")]
            self.assertGreater(len(hits),0)
            n = np.cross(hits[:,1]-hits[:,0],hits[:,2]-hits[:,0])
            z = hits[:,0,2] - (n[:,:2]*([x,y]-hits[:,0,:2])).sum(axis=1)/n[:,2]
            np.testing.assert_allclose(z,wanted,atol=.0001)

    def test_original_tin_plane_gaps_and_normals(self):
        xyz = [(-100,-100,-35), (100,-100,5), (-100,100,25), (-100,-100,-35)]
        with TemporaryDirectory() as folder:
            path = Path(folder) / "dem.gml"
            path.write_text("<CityModel><TINRelief><lod>1</lod><Triangle><exterior><LinearRing><posList>"
                            + self.coords(xyz) + "</posList></LinearRing></exterior></Triangle></TINRelief></CityModel>")
            source = SimpleNamespace(folder=path.parent, url=path.as_uri(), local=lambda: path)
            ground, used = survey_terrain.sample(self.location, [source])
            self.assertEqual(used, [source.url])
            self.assertTrue(np.isnan(ground[0, 0]))
            # NAV centres (-1,-1) and (-51,-51) are on the original inclined plane.
            self.assertAlmostEqual(float(ground[125,124]), 14.5, places=4)
            self.assertAlmostEqual(float(ground[150,99]), -10.5, places=4)
            path.unlink()
            cached, _ = survey_terrain.sample(self.location, [source])
            np.testing.assert_equal(cached, ground)
        vertices = terrain_mesh(np.nan_to_num(ground))
        row = vertices[(vertices[:,0] == -51) & (vertices[:,1] == -51)][0]
        normal = np.array([-.2,-.3,1.])
        self.assertAlmostEqual(float(row[2]), -10.5, places=4)
        np.testing.assert_allclose(row[5:], normal/np.linalg.norm(normal), atol=1e-5)

    def test_survey_objects_without_buildings(self):
        base = lambda x,y: 4.5
        with TemporaryDirectory() as folder:
            path = Path(folder) / "street.gml"
            tree = self.coords([(5,5,7)])
            loop = self.coords([(0,0,100), (1,0,100), (0,0,105), (0,0,100)])
            path.write_text(f"""<CityModel><member><SolitaryVegetationObject><height>8</height>
                <lod1Geometry><Point><pos>{tree}</pos></Point></lod1Geometry></SolitaryVegetationObject></member>
                <member><CityFurniture><function>4900</function><lod2Geometry><Polygon><exterior><LinearRing>
                <posList>{loop}</posList></LinearRing></exterior></Polygon></lod2Geometry></CityFurniture></member></CityModel>""")
            vertices = []
            trunks = survey_trees.plant(path, self.location.ring, base, vertices)
            np.testing.assert_allclose(trunks, [(5,5)], atol=1e-5)
            self.assertEqual(len(vertices), 12)
            source = SimpleNamespace(local=lambda: path, folder=path.parent)
            batches, obstacles, counts, points = survey_buildings.furniture(source, [], base, self.location,
                                                                            path.parent, 0, 96)
            self.assertEqual((counts["4900"], len(obstacles), len(points)), (1,1,0))
            np.testing.assert_allclose(np.sort(batches[0][:,2]), [4,4,9])
            with patch.object(street_points, "mapped_nodes", side_effect=AssertionError("Redundant OSM lookup")):
                result = street_points.add_points(self.location, base, [], [], [], trunks, [], vertices, path.parent, 1,
                                                  need_trees=False, need_signals=False)
                self.assertEqual(result, ([], [], 0, 0, True))

    def test_level_building_connects_to_sloping_ground(self):
        rim = np.array([(0,0,5), (10,0,5), (10,10,5), (0,10,5), (0,0,5)], dtype=float)
        vertices = []
        survey_buildings.foundation(rim, lambda x,y: .5*x, vertices)
        xyz = np.asarray(vertices)[:,:3]
        self.assertEqual(xyz[:,2].max(), 5.)
        self.assertLess(xyz[xyz[:,0]==0,2].min(), 0.)
        survey_buildings.foundation(rim, lambda x,y: 6., empty := [])
        self.assertEqual(empty, [])

    def test_mapped_tree_and_curb_signal(self):
        nodes = [(6,8,{"natural":"tree","height":"9 m"}), (0,0,{"highway":"traffic_signals"})]
        with TemporaryDirectory() as folder, patch.object(street_points, "mapped_nodes", return_value=(nodes, True)):
            trees, leaves = [], []
            meshes, obstacles, nt, ns, ok = street_points.add_points(
                self.location, lambda x,y: 5., [(box(-40,-4,40,4),8,"road")], [], [], trees, [], leaves,
                Path(folder), 0, need_trees=True, need_signals=True)
            self.assertEqual((nt, ns, ok, trees), (1,1,True,[(6,8)]))
            self.assertAlmostEqual(abs(obstacles[0].centroid.y), 4.)
            self.assertEqual(meshes[0][:,2].min(), 5.)
            self.assertEqual(np.ptp(np.asarray(leaves)[:,2]), 9.)
            self.assertTrue((Path(folder) / "Kannai_0.png").is_file())

    def test_woodland_respects_clearings_and_mapped_trees(self):
        stand = (box(-40,-40,40,40), 0, "wood")
        road = (box(-40,-4,40,4), 8, "road")
        trees = [(13.,15.)]
        count = street_points.plant_woodland(self.location, [stand], [road], trees, lambda x,y: 0., [])
        self.assertGreater(count, 0)
        self.assertEqual(count, len(trees)-1)
        for x, y in trees[1:]:
            self.assertLess(max(abs(x), abs(y)), 40)
            self.assertGreater(abs(y), 4)
            self.assertGreater(np.hypot(x-13, y-15), 5)

    def test_tree_rows_and_planting_beds_use_the_pavement_height(self):
        from shapely.geometry import Point
        # A sloping sidewalk, with the same footprint as an overpass above it.
        walk = np.array([[-30,-10,.2],[40,-10,.9],[-30,40,.2]])
        faces = np.array([walk, walk+[0,0,8], [[0,0,0],[0,0,.2],[0,4,.2]]])
        height = survey_pavement.placement_height(faces, lambda x,y: 0.)
        self.assertAlmostEqual(height(0,0),.5)
        self.assertEqual(height(42,42),0.)
        bed = box(-26,-2,20,2)
        areas = [(4,[np.asarray(bed.exterior.coords)]), (1,[np.asarray(box(6,-4,12,4).exterior.coords)])]
        blocked = box(-8,-4,-2,4)
        trees, leaves = [(-21.,0.)], []
        row, planting = street_points.plant_street_trees(areas, [Point(-21,0), Point(0,6), Point(-5,0)],
            [blocked], trees, height, leaves)
        self.assertEqual(row,1)
        self.assertGreater(planting,0)
        for i,(x,y) in enumerate(trees[1:]):
            self.assertAlmostEqual(min(v[2] for v in leaves[i*12:i*12+12]),height(x,y)-.05)
            self.assertFalse(blocked.covers(Point(x,y)))
            self.assertFalse(6 <= x <= 12 and -4 <= y <= 4)
            self.assertTrue(all(np.hypot(x-a,y-b)>=4.5 for a,b in trees[:i+1]))

    def test_tree_row_query_also_returns_ways_outside_the_pin(self):
        def way(ident, offset):
            return {"type":"way","id":ident,"tags":{"natural":"tree_row"},
                    "geometry":[{"lat":35., "lon":139.+x/self.location.lon_scale}
                                for x in (offset,offset+30)]}
        data = {"elements":[way(1,360),way(2,0)]}
        response = SimpleNamespace(raise_for_status=lambda:None, json=lambda:data)
        with TemporaryDirectory() as tmp, patch.object(street_points,"CACHE",Path(tmp)), \
                patch.object(street_points.requests,"get",return_value=response):
            nodes, ok = street_points.mapped_nodes(self.location)
        self.assertTrue(ok)
        self.assertEqual(len(nodes),3)
        self.assertTrue(all(0<x<30 and abs(y)<.01 for x,y,_ in nodes))


if __name__ == "__main__":
    unittest.main()
