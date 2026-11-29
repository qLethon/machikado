# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "shapely>=2", "pillow", "lxml", "requests", "mapbox-earcut"]
# ///
"""Verify the independent water surface, shoreline, paved crossings and dry islands."""

import struct
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
import shapely
from shapely.geometry import LineString, Polygon, box

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import river_surface
from build_geometry import terrain_mesh
from survey_pavement import pavement_mesh


def at(mesh, x, y):
    triangles = mesh.reshape(-1,3,mesh.shape[-1])
    indices = shapely.STRtree(shapely.polygons(triangles[:,:,:2])).query(shapely.Point(x,y),predicate="intersects")
    hits = triangles[indices,:,:3].astype(float)
    n = np.cross(hits[:,1]-hits[:,0], hits[:,2]-hits[:,0])
    return hits[:,0,2] - (n[:,:2]*([x,y]-hits[:,0,:2])).sum(axis=1)/n[:,2]


class RiverSurfaceTest(unittest.TestCase):
    def setUp(self):
        self.ground = np.full((250,250),5,dtype="<f4")
        self.base = terrain_mesh(self.ground)
        self.survey = np.empty((0,3,3),dtype="<f4")

    def test_channel_island_shoreline_and_measured_level(self):
        p = Polygon([(-8.3,-13.4),(7.7,-11.2),(9.1,17.8),(-12.6,11.4)],
                    [[(-2,-3),(1,-4),(2,3),(-2,2)]])
        # The source uses absolute metres. Walk and render use local metres.
        water = [(p,(.015,-.005,100.),"survey")]
        dry,banks,decks,surface = river_surface.build(self.base,self.ground,98,water,[],self.survey)
        area = np.cross(surface.reshape(-1,3,3)[:,1]-surface.reshape(-1,3,3)[:,0],
                        surface.reshape(-1,3,3)[:,2]-surface.reshape(-1,3,3)[:,0])[:,2]/2
        self.assertTrue((area>0).all())
        self.assertAlmostEqual(area.sum(),p.area,places=4)
        self.assertEqual(len(at(dry,4,3)),0)
        self.assertAlmostEqual(at(surface,4,3)[0],2+.015*4-.005*3,places=5)
        self.assertTrue(np.allclose(at(dry,0,0),5))
        self.assertEqual(len(at(surface,0,0)),0)
        self.assertEqual(len(decks),0)
        self.assertTrue(np.isfinite(banks).all())
        self.assertTrue((banks[:,3]==-3).all())
        self.assertTrue(np.all(shapely.distance(shapely.points(banks[:,:2]),p.boundary)<1e-5))
        self.assertAlmostEqual(banks[:,2].max(),5)
        self.assertLess(banks[:,2].min(),2.)
        self.assertTrue(np.any(shapely.distance(shapely.points(banks[:,:2]),p.interiors[0])<1e-5))

    def test_bridge_over_water_preserves_measured_road_and_fills_only_the_gap(self):
        river = box(-10,-70,10,70)
        water = [(river,None,"osm")]
        self.ground[:,122:128] = 1
        road = [(box(-20,-3,20,3),0,"bridge")]
        survey = np.asarray([[[0,-3,5.4],[10,-3,5.8],[10,3,5.8]],[[0,-3,5.4],[10,3,5.8],[0,3,5.4]]])
        dry,banks,decks,surface = river_surface.build(terrain_mesh(self.ground),self.ground,0,water,road,survey)
        street = pavement_mesh(dry,survey,self.ground)
        self.assertAlmostEqual(at(street,5,1)[0],5.6,places=5)
        self.assertEqual(len(at(decks,5,1)),0)
        self.assertGreater(at(decks,-5,1)[0],at(surface,-5,1)[0]+2.)
        self.assertTrue(np.allclose(at(decks,0,1),5.4))
        self.assertTrue(np.allclose(at(decks,-10,1),5.))
        self.assertEqual(len(at(decks,1,12)),0)
        self.assertTrue(np.allclose(at(surface,4,15),1))
        solid = banks[banks[:,3]==-3]
        self.assertTrue((np.abs(solid[:,1])>=3.).all())
        self.assertTrue((np.abs(banks[banks[:,3]==-4,1])<3.03).all())
        edges = shapely.linestrings(banks.reshape(-1,6,8)[:,:2,:2])
        joined = shapely.union_all(edges)
        self.assertAlmostEqual(river.boundary.difference(joined).length,0.)

    def test_only_a_real_crossing_can_make_a_deck(self):
        river = box(-10,-80,10,80)
        crossing = LineString([(-20,12),(20,12)])
        quay = LineString([(-10.4,-60),(-9.6,-45),(-10.4,-25)])
        tagged = box(-3,-22,5,-1)  # A tagged viaduct can run lengthwise over a river.
        tiles = {"road_centerline":[(crossing,6,"cross"),(quay,4,"quay")],
                 "bridge":[(tagged,8,"tagged")]}
        spans = river_surface.crossings(river,tiles)
        self.assertTrue(spans.covers(shapely.Point(1,12)))
        self.assertTrue(spans.covers(shapely.Point(1,-10)))
        self.assertFalse(spans.covers(shapely.Point(-9.7,-43)))

    def test_dry_district_keeps_terrain_and_writes_an_empty_surface(self):
        dry,banks,decks,surface = river_surface.build(self.base,self.ground,0,[],[],self.survey)
        self.assertIs(dry,self.base)
        self.assertEqual([len(banks),len(decks),len(surface)],[0,0,0])
        with TemporaryDirectory() as tmp:
            path = Path(tmp)/"water.mesh"
            river_surface.write(path,surface)
            self.assertEqual(path.read_bytes(),struct.pack("<4sI",b"MWW1",0))


if __name__=="__main__":
    unittest.main()
