"""Prepare reusable vector tiles, then read only the features around the pin."""

import json
import math
import os
import sqlite3
import tempfile
import time
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor

import mapbox_vector_tile
import numpy as np
import requests
import shapely
from PIL import Image
from scipy import ndimage
from shapely.affinity import affine_transform
from shapely.geometry import box, shape

from district_sources import CACHE, fetch
from district_water import waterway_width


ZOOM = 14
TILES = 2**ZOOM
STREET_PIXELS = 3072
PHOTO_ZOOM = 18
ROAD_WIDTH = {"motorway": 17, "trunk": 14, "primary": 12, "secondary": 10,
             "tertiary": 8, "minor": 6, "service": 4, "track": 3, "path": 2.5,
             "pedestrian": 5, "busway": 6, "bus_guideway": 5, "living_street": 5}


def tile_xy(lon, lat, count):
    return (lon + 180) / 360 * count, (1 - np.arcsinh(np.tan(np.radians(lat))) / np.pi) * count / 2


def tile_template():
    path = CACHE / "openfreemap" / "planet.json"
    stale = path.is_file() and time.time() - path.stat().st_mtime > 86400
    try:
        fetch("https://tiles.openfreemap.org/planet", path, refresh=stale)
    except requests.RequestException:
        if not path.is_file():
            raise
    return json.loads(path.read_bytes())["tiles"][0]


def prepare_tile(template, x, y):
    release = template.split("/{z}")[0].split("/")[-1]
    folder = CACHE / "openfreemap" / release / str(ZOOM) / str(x % TILES)
    index = folder / f"{y}-v5.sqlite"
    if index.is_file():
        return index
    raw = folder / f"{y}.pbf"
    try:
        fetch(template.format(z=ZOOM, x=x % TILES, y=y), raw)
        layers = mapbox_vector_tile.decode(raw.read_bytes(), default_options={"y_coord_down": True})
    except requests.HTTPError as exc:
        if exc.response.status_code != 404:
            raise
        layers = {}

    with tempfile.NamedTemporaryFile(dir=folder, delete=False) as temp:
        path = temp.name
    try:
        db = sqlite3.connect(path)
        try:
            db.execute("CREATE TABLE features(kind, id, value, xmin, ymin, xmax, ymax, geom)")
            for layer in ("building", "transportation", "water", "waterway", "landcover"):
                if layer not in layers:
                    continue
                extent = layers[layer]["extent"]
                for feature in layers[layer]["features"]:
                    props = feature["properties"]
                    if layer == "landcover" and props.get("class") != "wood":
                        continue
                    kind = layer
                    value = 0.
                    if layer == "building":
                        value = float(props.get("render_height") or 6)
                    elif layer == "transportation":
                        value = ROAD_WIDTH.get(props.get("class"))
                        if not value or props.get("brunnel") == "tunnel":
                            continue
                        if props.get("brunnel") == "bridge":
                            kind = "bridge"
                    elif layer == "waterway":
                        value = waterway_width(props)
                        if not value:
                            continue
                    elif layer == "water" and props.get("brunnel") == "tunnel":
                        continue
                    geom = shape(feature["geometry"])
                    if geom.is_empty:
                        continue
                    # Store fractional tile coordinates so a nearby pin can reuse the index.
                    geom = affine_transform(geom, (1/extent, 0, 0, 1/extent, 0, 0))
                    for part in shapely.get_parts(geom):
                        if not part.is_valid:
                            part = part.buffer(0)
                        if not part.is_empty:
                            db.execute("INSERT INTO features VALUES(?,?,?,?,?,?,?,?)",
                                       (kind, str(feature["id"]), value, *part.bounds, part.wkb))
            db.commit()
        finally:
            db.close()
        # Another pin can finish the same immutable tile while this one is decoding.
        try:
            os.rename(path, index)
        except FileExistsError:
            pass
    finally:
        if os.path.exists(path):
            os.unlink(path)
    return index


def tile_range(location, radius):
    cx, cy = tile_xy(location.lon, location.lat, TILES)
    metres = 360 * location.lon_scale / TILES
    # Convert Mercator Y to the same northing used by the survey and DEM.
    north = metres * 110950 / 111320
    tiles = [(x, y) for x in range(math.floor(cx-radius/metres), math.floor(cx+radius/metres)+1)
             for y in range(math.floor(cy-radius/north), math.floor(cy+radius/north)+1)]
    return cx, cy, metres, north, tiles


def prepare(location):
    *_, tiles = tile_range(location, 520)
    template = tile_template()
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda xy: prepare_tile(template, *xy), tiles))
    elevation(location)
    gsi_raster(location, STREET_PIXELS, PHOTO_ZOOM, "seamlessphoto", "jpg")


def features(location, radius=520):
    from build_geometry import pieces

    cx, cy, metres, north, tiles = tile_range(location, radius)
    template = tile_template()
    collected = defaultdict(list)
    view = box(-radius, -radius, radius, radius)
    with ThreadPoolExecutor(max_workers=4) as pool:
        indexes = pool.map(lambda xy: prepare_tile(template, *xy), tiles)
        for (x, y), index in zip(tiles, indexes):
            left, top = (x - cx)*metres, (cy - y)*north
            bounds = view.intersection(box(left, top-north, left+metres, top))
            db = sqlite3.connect(index)
            try:
                # Include road centrelines just outside the box by half their width.
                rows = db.execute("SELECT kind,id,value,geom FROM features WHERE xmax>=? AND xmin<=? AND ymax>=? AND ymin<=?",
                                  ((-radius-left-10)/metres, (radius-left+10)/metres,
                                   (top-radius-10)/north, (top+radius+10)/north))
                for kind, ident, value, data in rows:
                    geom = affine_transform(shapely.from_wkb(data), (metres, 0, 0, -north, left, top))
                    if kind in ("transportation", "bridge") and geom.geom_type.endswith("LineString"):
                        line = geom.intersection(bounds)
                        if line.length:
                            collected["road_centerline", ident, value].append(line)
                        geom = geom.buffer(value / 2, quad_segs=2)
                    clipped = geom.intersection(bounds)
                    if clipped.area > .3 or (kind == "waterway" and clipped.length > 0):
                        collected[kind, ident, value].append(clipped)
            finally:
                db.close()
    result = defaultdict(list)
    for (kind, ident, value), fragments in collected.items():
        merged = fragments[0] if len(fragments) == 1 else shapely.union_all(fragments)
        if kind == "road_centerline":
            result[kind].extend((line, value, ident) for line in shapely.get_parts(shapely.line_merge(merged))
                                if not line.is_empty)
        elif kind == "waterway":
            result[kind].append((merged, value, ident))
        else:
            entries = [(p, value, ident) for p in pieces(merged)]
            result[kind].extend(entries)
            if kind == "bridge":
                result["transportation"].extend(entries)
    return result


def gsi_raster(location, size, zoom, layer, extension):
    # Pixel centres use the same east/north reference as the mesh, navigation and OSM masks.
    if not (20 <= location.lat <= 46.5 and 122 <= location.lon <= 154.5):
        return None
    axis = (np.arange(size) + .5) * (500 / size) - 250
    px, py = tile_xy(location.lon + axis / location.lon_scale, location.lat - axis / 110950,
                     2**zoom * 256)
    x0, y0 = int(px[0] // 256), int(py[0] // 256)
    nx, ny = int(px[-1] // 256) - x0 + 1, int(py[-1] // 256) - y0 + 1
    tiles = [(x, y) for x in range(x0, x0 + nx) for y in range(y0, y0 + ny)]

    def load(coord):
        x, y = coord
        key = f"{layer}/{zoom}/{x}/{y}.{extension}"
        # Also reuse the DEM tiles cached by earlier survey builds.
        path = CACHE / (f"dem-{x}-{y}.png" if layer == "dem_png" else key)
        try:
            fetch("https://cyberjapandata.gsi.go.jp/xyz/" + key, path, timeout=(3, 7))
            with Image.open(path) as im:
                return coord, im.convert("RGB")
        except (requests.RequestException, OSError):
            return coord, None

    missing = (128, 0, 0) if layer == "dem_png" else (0, 0, 0)
    canvas = Image.new("RGB", (nx * 256, ny * 256), missing)
    cover = Image.new("L", canvas.size)
    with ThreadPoolExecutor(max_workers=8) as pool:
        for (x, y), tile in pool.map(load, tiles):
            if tile is not None:
                left, top = (x-x0)*256, (y-y0)*256
                canvas.paste(tile, (left, top))
                cover.paste(255, (left, top, left+256, top+256))
    if not cover.getbbox():
        return None
    step_x, step_y = (px[-1]-px[0])/(size-1), (py[-1]-py[0])/(size-1)
    extent = (px[0]-x0*256-step_x/2, py[0]-y0*256-step_y/2,
              px[-1]-x0*256+step_x/2, py[-1]-y0*256+step_y/2)
    return canvas, cover, extent


def gsi_ground(location):
    raster = gsi_raster(location, 250, 14, "dem_png", "png")
    if raster is None:
        return None
    canvas, _, extent = raster
    rgb = np.asarray(canvas, dtype=np.int32)
    value = rgb[:,:,0]*65536 + rgb[:,:,1]*256 + rgb[:,:,2]
    valid = value != 8388608
    if not valid.any():
        return None
    ground = np.where(value < 8388608, value, value - 16777216).astype(np.float32) * .01
    # Interpolate decoded metres. Interpolating RGB would corrupt signed heights at byte boundaries.
    if not valid.all():
        nearest = ndimage.distance_transform_edt(~valid, return_indices=True, return_distances=False)
        ground = ground[tuple(nearest)]
    surface = Image.fromarray(ground).transform((250,250), Image.Transform.EXTENT, extent, Image.Resampling.BILINEAR)
    footprint = Image.fromarray(valid).transform((250,250), Image.Transform.EXTENT, extent)
    return np.asarray(surface).copy() if footprint.getbbox() else None


def aerial_photo(location, size):
    raster = gsi_raster(location, size, PHOTO_ZOOM, "seamlessphoto", "jpg")
    if raster is None:
        return None
    canvas, cover, extent = raster
    return (canvas.transform((size,size), Image.Transform.EXTENT, extent, Image.Resampling.BICUBIC),
            cover.transform((size,size), Image.Transform.EXTENT, extent))


def elevation(location, buildings=()):
    surveyed = gsi_ground(location)
    if surveyed is not None:
        return surveyed, "GSI DEM"

    axis = np.arange(-249, 250, 2)
    z = 13
    px, py = tile_xy(location.lon + axis/location.lon_scale, location.lat - axis/110950, 2**z * 256)
    px, py = np.floor(px).astype(int), np.floor(py).astype(int)
    ground = np.empty((len(py), len(px)), dtype=np.float32)
    for x in np.unique(px // 256):
        for y in np.unique(py // 256):
            key = f"{z}/{x % (2**z)}/{y}.png"
            path = fetch("https://s3.amazonaws.com/elevation-tiles-prod/terrarium/" + key, CACHE / "terrarium" / key)
            with Image.open(path) as im:
                tile = np.asarray(im.convert("RGB"), dtype=np.float32)
            rows, cols = py // 256 == y, px // 256 == x
            rgb = tile[np.ix_(py[rows] % 256, px[cols] % 256)]
            ground[np.ix_(rows, cols)] = rgb[:,:,0]*256 + rgb[:,:,1] + rgb[:,:,2]/256 - 32768
    ground = ndimage.gaussian_filter(ground, 3)
    if buildings:
        from build_geometry import paint
        from PIL import ImageDraw
        # Global surface models can include rooftops. Suppress isolated peaks only near built-up land.
        built = Image.new("L", (250,250))
        draw = ImageDraw.Draw(built)
        for polygon, _, _ in buildings:
            paint(draw, polygon, 250, 255, 0)
        distance = ndimage.distance_transform_edt(np.asarray(built) == 0) * 2
        weight = np.clip(1 - distance / 45, 0, 1)
        # Reflect the local trend at the district edges to preserve genuine hillside grades.
        pad = 36
        padded = np.pad(ground, pad, mode="reflect", reflect_type="odd")
        base = ndimage.grey_opening(padded, size=(31,31))[pad:-pad,pad:-pad]
        ground -= weight * np.maximum(0, ground - ndimage.gaussian_filter(base, 5))
    return ground.astype("<f4"), "Mapzen Terrain Tiles"
