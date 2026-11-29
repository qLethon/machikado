"""Use mapped OSM trees and traffic signals when the local PLATEAU layer is absent."""

import hashlib
import json
import math
import os
import tempfile
from functools import lru_cache

import numpy as np
import requests
import shapely
from PIL import Image
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import nearest_points

from district_sources import CACHE
from survey_trees import tree_cards


def mapped_nodes(location):
    west, south, east, north = location.bounds(250)
    spans = [(west, east)]
    if east > 180:
        spans = [(west, 180), (-180, east-360)]
    elif west < -180:
        spans = [(west+360, 180), (-180, east)]
    nodes = {}
    for left, right in spans:
        # Snap the request outwards so nearby districts share the small point extract.
        bbox = ",".join(f"{v:.3f}" for v in (math.floor(south*200)/200, math.floor(left*200)/200,
                                               math.ceil(north*200)/200, math.ceil(right*200)/200))
        cache = CACHE / "osm-street-points-v2" / (hashlib.sha256(bbox.encode()).hexdigest() + ".json")
        if cache.is_file():
            elements = json.loads(cache.read_bytes())
        else:
            query = (f'[out:json][timeout:15];(node[natural=tree]({bbox});node[highway=traffic_signals]({bbox});'
                     f'way[natural=tree_row]({bbox}););out geom;')
            for server in ("overpass.openstreetmap.fr", "overpass-api.de"):
                try:
                    response = requests.get(f"https://{server}/api/interpreter", params={"data": query},
                                            headers={"User-Agent": "MapwarDistrictGenerator/1.0"}, timeout=(4, 20))
                    response.raise_for_status()
                    data = response.json()
                    if "remark" in data or not isinstance(data.get("elements"), list):
                        continue
                    elements = data["elements"]
                    break
                except (requests.RequestException, ValueError):
                    continue
            else:
                return [], False
            cache.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=cache.parent, delete=False, mode="w") as out:
                json.dump(elements, out)
            os.replace(out.name, cache)
        def local(node):
            return (((node["lon"] - location.lon + 180) % 360 - 180) * location.lon_scale,
                    (node["lat"] - location.lat) * 110950)

        for item in elements:
            if item["type"] == "way":
                coords = [local(p) for p in item.get("geometry", []) if p and "lat" in p]
                if len(coords) < 2:
                    continue
                row = LineString(coords).intersection(box(-249.8,-249.8,249.8,249.8))
                for j, segment in enumerate(shapely.get_parts(row)):
                    if segment.is_empty or segment.geom_type != "LineString":
                        continue
                    count = max(1, round(segment.length / 9))
                    for i in range(count):
                        p = segment.interpolate((i+.5)/count, normalized=True)
                        nodes["row",item["id"],j,i] = (p.x,p.y,item["tags"])
            else:
                x, y = local(item)
                if max(abs(x), abs(y)) < 250:
                    nodes[item["id"]] = (x, y, item["tags"])
    return list(nodes.values()), True


# A small shared colour map for point-only signal records. Survey meshes use their own materials.
SIGNAL_COLORS = [(107, 111, 107), (43, 48, 45), (79, 132, 103), (166, 131, 61), (159, 77, 65)]


@lru_cache(maxsize=1)
def signal_template():
    vertices = []
    def face(corners, color):
        p = np.array(corners)
        normal = np.cross(p[1]-p[0], p[2]-p[0])
        normal /= np.linalg.norm(normal)
        for j in range(1, len(p)-1):
            for i in (0, j, j+1):
                vertices.append((*p[i], (color+.5)/len(SIGNAL_COLORS), .5, *normal))

    def box(x0, x1, y0, y1, z0, z1, color):
        p = [(x,y,z) for z in (z0,z1) for y in (y0,y1) for x in (x0,x1)]
        for ids in ((0,2,3,1),(4,5,7,6),(0,1,5,4),(1,3,7,5),(3,2,6,7),(2,0,4,6)):
            face([p[i] for i in ids], color)

    angles = np.arange(9) * math.tau/8
    ring = [(.11*math.cos(a), .11*math.sin(a)) for a in angles]
    for (ax,ay), (bx,by) in zip(ring, ring[1:]):
        face([(ax,ay,0.), (bx,by,0.), (bx,by,5.4), (ax,ay,5.4)], 0)
    box(0., 2.15, -.06, .06, 5.12, 5.24, 0)
    box(1.48, 2.65, -.18, .12, 4.68, 5.13, 1)
    for i, color in enumerate((2,3,4)):
        face([(1.70+i*.37+.145*math.cos(a), -.19, 4.91+.145*math.sin(a)) for a in angles[:-1]], color)
    return np.asarray(vertices, dtype="<f4")


def add_points(location, altitude, roads, buildings, water, trees, signal_locations, tree_mesh,
               full, first_slot, *, need_trees, need_signals, rows=None):
    nodes, available = mapped_nodes(location) if need_trees or need_signals else ([], True)
    blocked = shapely.union_all([p for p, _, _ in [*buildings, *water]]) if nodes else None
    road = shapely.union_all([p for p, _, _ in roads]) if need_signals and nodes else None
    signals = [(x, y, 0.) for x, y in signal_locations]
    osm_trees = osm_signals = 0
    for x, y, tags in nodes:
        point = Point(x,y)
        if need_trees and rows is not None and tags.get("natural") == "tree_row":
            rows.append(point)
        if need_trees and tags.get("natural") == "tree" and not blocked.covers(point):
            try:
                height = float(tags.get("height", "6").removesuffix("m").strip())
            except ValueError:
                height = 6
            tree_cards(x, y, altitude(x,y), height if 0 < height <= 120 else 6, tree_mesh)
            trees.append((x,y))
            osm_trees += 1
        if need_signals and tags.get("highway") == "traffic_signals":
            # OSM often records the intersection centre. Put its representative pole at the curb.
            angle = 0.
            if not road.is_empty and road.covers(point):
                curb = nearest_points(point, road.boundary)[1]
                if 0.01 < curb.distance(point) < 25:
                    angle = math.atan2(y-curb.y, x-curb.x)
                    x, y = curb.x, curb.y
            if max(abs(x),abs(y)) < 250 and not blocked.covers(Point(x,y)):
                signals.append((x,y,angle))
                osm_signals += 1
    batches, obstacles = [], []
    if signals:
        full.mkdir(parents=True, exist_ok=True)
        Image.fromarray(np.uint8([SIGNAL_COLORS])).resize((160,32), Image.Resampling.NEAREST).save(full / f"Kannai_{first_slot}.png")
        for x,y,angle in signals:
            vertices = signal_template().copy()
            c, s = math.cos(angle), math.sin(angle)
            rotation = np.array([[c,s],[-s,c]])
            vertices[:,:2] = vertices[:,:2] @ rotation + (x,y)
            vertices[:,5:7] = vertices[:,5:7] @ rotation
            vertices[:,2] += altitude(x,y)
            batches.append(vertices)
            obstacles.append(Point(x,y).buffer(.25))
        batches = [np.concatenate(batches)]
    return batches, obstacles, osm_trees, osm_signals, available


def plant_street_trees(areas, rows, exclusions, trees, altitude, geom):
    """Fill mapped rows and PLATEAU planting areas where individual trunks are missing."""
    def polygons(label):
        shapes = [Polygon(rings[0], rings[1:]) for kind, rings in areas if kind == label]
        return shapely.union_all([p for p in shapes if p.is_valid and p.area])

    beds = polygons(4)
    if not rows and beds.is_empty:
        return 0, 0
    blocked = shapely.union_all([polygons(1), *exclusions])
    shapely.prepare(blocked)
    def place(p):
        if max(abs(p.x), abs(p.y)) >= 250 or blocked.covers(p):
            return False
        if any((p.x-x)**2 + (p.y-y)**2 < 4.5**2 for x,y in trees):
            return False
        tree_cards(p.x, p.y, altitude(p.x,p.y), 6., geom)
        trees.append((p.x,p.y))
        return True

    row_count = sum(place(p) for p in rows)
    bed_count = 0
    beds = beds.intersection(box(-250,-250,250,250)).buffer(-.2)
    for bed in shapely.get_parts(beds):
        if bed.is_empty or bed.area < .2:
            continue
        # Slice across the long axis. The midpoint of each cross-section stays
        # inside curved strips and avoids holes in the planting area.
        rect = np.asarray(bed.minimum_rotated_rectangle.exterior.coords)
        edges = np.diff(rect, axis=0)
        lengths = np.linalg.norm(edges, axis=1)
        axis = edges[lengths.argmax()] / lengths.max()
        across = np.array([-axis[1], axis[0]])
        proj = rect @ axis
        count = max(1, round(np.ptp(proj) / 9))
        for i in range(count):
            centre = axis * (proj.min() + np.ptp(proj)*(i+.5)/count)
            section = bed.intersection(LineString([centre-800*across, centre+800*across]))
            for part in shapely.get_parts(section):
                if part.geom_type == "LineString" and part.length >= .4:
                    bed_count += place(part.interpolate(.5, normalized=True))
    return row_count, bed_count


def plant_woodland(location, polygons, exclusions, trees, altitude, geom):
    """OSM wood polygons locate stands; individual positions inside them are estimates."""
    if not polygons:
        return 0
    forest = shapely.union_all([p for p, _, _ in polygons])
    occupied = [p for p, _, _ in exclusions]
    occupied.extend(Point(x,y).buffer(5) for x,y in trees)
    forest = forest.difference(shapely.union_all(occupied)).buffer(-1.5)
    if forest.is_empty:
        return 0
    # Anchor the planting grid in geographic coordinates, including across neighboring pins.
    north0 = location.lat * 110950
    plant_count = 0
    for row in range(math.floor((north0-250)/9), math.ceil((north0+250)/9)):
        scale = 111320 * math.cos(math.radians(row*9/110950))
        east0 = location.lon * scale
        cols = np.arange(math.floor((east0-250)/9), math.ceil((east0+250)/9))
        rng = np.random.default_rng(row & 0xffffffff)
        phase = rng.uniform(0, math.tau)
        x = (cols*9 + 2.3*np.sin(cols*7.1+phase) - east0) * location.lon_scale/scale
        y = row*9 + 2.3*np.sin(cols*5.3+phase) - north0
        for col in np.flatnonzero(shapely.contains_xy(forest, x, y)):
            height = 7 + 1.7*math.sin(cols[col]*3.3 + phase)
            tree_cards(x[col], y[col], altitude(x[col], y[col]), height, geom)
            trees.append((x[col], y[col]))
            plant_count += 1
    return plant_count
