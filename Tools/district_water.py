"""Collect surveyed water surfaces, mapped banks and open watercourses at a pin."""

import sqlite3
import tempfile
from collections import defaultdict
from pathlib import Path

import numpy as np
import requests
import shapely
from lxml import etree
from shapely.affinity import affine_transform
from shapely.geometry import Polygon

from survey_terrain import envelope


CHANNEL_WIDTH_M = {"river": 8., "canal": 4., "stream": 1.8, "drain": 1., "ditch": .8}


def waterway_width(properties):
    # OpenMapTiles' waterway layer carries the course and class, usually without a width.
    # A covered or underground watercourse should never cut a river through the street.
    if (properties.get("brunnel") in ("tunnel", "bridge") or properties.get("intermittent") in (1, "1")
            or properties.get("covered") in ("yes", 1)):
        return None
    default = CHANNEL_WIDTH_M.get(properties.get("class"))
    if default is None:
        return None
    try:
        width = float(properties["width"])
        return width if np.isfinite(width) and width > 0 else default
    except (TypeError, ValueError, KeyError):
        return default


def _surfaces(source):
    # One regional wtr file may contain tens of thousands of triangles. Index it once for nearby pins.
    index = source.folder / "water-surfaces-v1.sqlite"
    if index.exists():
        return index
    path = source.local()
    with tempfile.NamedTemporaryFile(dir=index.parent, delete=False) as temporary:
        pending = Path(temporary.name)
    try:
        db = sqlite3.connect(pending)
        try:
            db.execute("CREATE TABLE surfaces (west, south, east, north, body, geom)")
            for _, body in etree.iterparse(str(path), events=("end",), tag="{*}WaterBody", huge_tree=True):
                ident = body.get("{http://www.opengis.net/gml}id", "")
                faces = body.findall(".//{*}WaterSurface/{*}lod3Surface/.//{*}Polygon")
                if not faces:
                    faces = body.findall(".//{*}WaterSurface/{*}lod2Surface/.//{*}Polygon")
                if not faces:
                    faces = body.findall("{*}lod1MultiSurface/.//{*}Polygon")
                for face in faces:
                    rings = []
                    for ring in face.findall("{*}exterior/{*}LinearRing") + face.findall("{*}interior/{*}LinearRing"):
                        positions = ring.findtext("{*}posList") or " ".join(p.text for p in ring.findall("{*}pos") if p.text)
                        xyz = np.fromstring(positions, sep=" ")
                        if len(xyz) < 9 or len(xyz) % 3 or not np.isfinite(xyz).all():
                            break
                        rings.append(xyz.reshape(-1, 3)[:, [1, 0, 2]])  # PLATEAU stores latitude first.
                    else:
                        if rings:
                            poly = Polygon(rings[0], rings[1:])
                            db.execute("INSERT INTO surfaces VALUES(?,?,?,?,?,?)", (*poly.bounds, ident, poly.wkb))
                body.clear()
                while body.getprevious() is not None:
                    del body.getparent()[0]
            db.commit()
        finally:
            db.close()
        # Concurrent builders can both finish; the already-published immutable file wins on Windows.
        try:
            pending.rename(index)
        except FileExistsError:
            pass
    finally:
        pending.unlink(missing_ok=True)
    return index


def _polygons(geometry):
    if geometry.geom_type == "Polygon":
        if not geometry.is_empty and geometry.area > 1.e-9:
            yield geometry
    elif hasattr(geometry, "geoms"):
        for part in geometry.geoms:
            yield from _polygons(part)


def _read_survey(source, location, clip):
    xmin, ymin, xmax, ymax = clip.bounds
    west, east = location.lon+xmin/location.lon_scale, location.lon+xmax/location.lon_scale
    south, north = location.lat+ymin/110950, location.lat+ymax/110950
    bounds = envelope(source)
    if len(bounds) and (bounds[0] > east or bounds[1] > north or bounds[2] < west or bounds[3] < south):
        return
    db = sqlite3.connect(_surfaces(source))
    try:
        sql = "SELECT body,geom FROM surfaces WHERE east>=? AND west<=? AND north>=? AND south<=?"
        transform = (location.lon_scale, 0., 0., 110950., -location.lon*location.lon_scale, -location.lat*110950.)
        for ident, data in db.execute(sql, (west, east, south, north)):
            poly = affine_transform(shapely.from_wkb(data), transform)
            vertices = np.asarray(poly.exterior.coords)[:-1]
            if not len(vertices) or poly.area == 0:
                continue
            heights = vertices[:, 2]
            if np.ptp(heights) < 1.e-7:
                plane = (0., 0., float(heights[0]))
            else:
                system = np.column_stack((vertices[:, :2], np.ones(len(vertices))))
                plane = tuple(np.linalg.lstsq(system, heights, rcond=None)[0])
            footprint = shapely.force_2d(poly)
            if not footprint.is_valid:
                footprint = shapely.make_valid(footprint)
            for part in _polygons(footprint.intersection(clip)):
                yield part, plane, ident
    finally:
        db.close()


def water_features(location, sources, tiles, clip):
    """Return disjoint (polygon, absolute elevation plane or None, id) and the sources used."""
    result, used = [], []
    covered = Polygon()
    for source in sources:
        groups = defaultdict(list)
        try:
            for part, plane, ident in _read_survey(source, location, clip):
                groups[ident, plane].append(part)
        except requests.RequestException:
            # Waterbody surveys are optional; the local map still has worldwide OSM coverage.
            continue
        added = []
        shapes = [shapely.union_all(parts) for parts in groups.values()]
        index = shapely.STRtree(shapes)
        for i, ((ident, plane), shape) in enumerate(zip(groups, shapes)):
            # Adjacent survey triangles share edges; only subtract faces with overlapping interiors.
            previous = [shapes[j] for j in index.query(shape) if j < i and shapes[j].relate_pattern(shape, "T********")]
            part = shape.difference(covered)
            if previous:
                part = part.difference(shapely.union_all(previous))
            for p in _polygons(part):
                result.append((p, plane, ident))
                added.append(p)
        if added:
            used.append(source.url)
            covered = covered.union(shapely.union_all(added))

    # Islands in the more precise source must stay dry even if a coarser outline omits them.
    survey_extent = shapely.union_all([Polygon(p.exterior) for p in _polygons(covered)])
    bank_tolerance = survey_extent.buffer(1.)
    mapped = shapely.union_all([p for p, _, _ in tiles.get("water", ())]).intersection(clip)
    for p in _polygons(mapped):
        # Sub-metre differences between sources at the same bank should not create a second strip.
        if not survey_extent.is_empty and bank_tolerance.covers(p):
            continue
        parts = list(_polygons(p.difference(survey_extent)))
        if parts:
            result.extend((part, None, "osm-water") for part in parts)
            if "OpenStreetMap / OpenFreeMap (water)" not in used:
                used.append("OpenStreetMap / OpenFreeMap (water)")

    footprints = survey_extent.union(mapped)
    banks = shapely.union_all([Polygon(p.exterior) for p in _polygons(footprints)])
    channels = []
    for line, width, _ in tiles.get("waterway", ()):
        # The trace inside mapped banks needs no estimated width, even in a narrow section.
        line = line.difference(banks)
        if not line.is_empty:
            channels.append(line.buffer(width / 2., cap_style="flat").intersection(clip))
    streams = list(_polygons(shapely.union_all(channels).difference(banks)))
    if streams:
        result.extend((p, None, "osm-waterway") for p in streams)
        used.append("OpenStreetMap / OpenFreeMap (waterway centreline, estimated width)")
    return result, used
