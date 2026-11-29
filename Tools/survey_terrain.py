"""Sample PLATEAU's original TIN faces at the district's walkable grid points."""

import os
import sqlite3
import tempfile
from pathlib import Path

import numpy as np
import requests
import shapely
from lxml import etree


def envelope(source):
    """The catalog can list a whole municipality mesh, split into several files."""
    cache = source.folder / "dem-envelope.txt"
    if cache.exists():
        return np.fromstring(cache.read_text(), sep=" ")
    local = source.folder / source.url.rsplit("/", 1)[-1]
    if local.exists():
        with local.open("rb") as stream:
            header = stream.read(32768)
    else:
        with requests.get(source.url, stream=True, timeout=(5, 20)) as response:
            response.raise_for_status()
            header = next(response.iter_content(32768), b"")
    parser = etree.XMLPullParser(events=("end",), tag="{*}Envelope")
    parser.feed(header)
    bounds = []
    for _, node in parser.read_events():
        if node.getparent().getparent() is node.getroottree().getroot():
            low = np.fromstring(node.findtext("{*}lowerCorner", ""), sep=" ")
            high = np.fromstring(node.findtext("{*}upperCorner", ""), sep=" ")
            if len(low) >= 2 and len(high) >= 2:
                bounds = [low[1], low[0], high[1], high[0]]
            break
    cache.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=cache.parent, delete=False, mode="w") as f:
        f.write(" ".join(map(str, bounds)))
    os.replace(f.name, cache)
    return bounds


def terrain_index(source):
    # Keep neighboring pins from repeatedly parsing hundreds of MB of CityGML.
    index = source.folder / "terrain-v1.sqlite"
    if index.is_file():
        return index
    path = source.local()
    with tempfile.NamedTemporaryFile(dir=index.parent, delete=False) as temp:
        pending = Path(temp.name)
    try:
        db = sqlite3.connect(pending)
        try:
            db.execute("CREATE TABLE patches (west, south, east, north, lod, triangles)")
            batch = []
            def flush():
                if batch:
                    xyz = np.stack(batch)
                    south, west = xyz[:, :, :2].min(axis=(0, 1))
                    north, east = xyz[:, :, :2].max(axis=(0, 1))
                    db.execute("INSERT INTO patches VALUES (?,?,?,?,?,?)",
                               (west, south, east, north, lod, xyz.tobytes()))
                    batch.clear()

            lod = 0
            for _, node in etree.iterparse(str(path), events=("end",), tag=("{*}lod", "{*}Triangle"), huge_tree=True):
                if etree.QName(node).localname == "lod":
                    flush()
                    lod = int(node.text or 0)
                    continue
                ring = node.find("{*}exterior/{*}LinearRing")
                if ring is not None:
                    positions = ring.findtext("{*}posList") or " ".join(p.text for p in ring.findall("{*}pos"))
                    values = np.fromstring(positions, sep=" ", dtype="<f8")
                    if values.size in (9, 12) and np.isfinite(values).all():
                        batch.append(values[:9].reshape(3, 3))
                node.clear()
                while node.getprevious() is not None:
                    del node.getparent()[0]
                if len(batch) >= 2048:
                    flush()
            flush()
            db.commit()
        finally:
            db.close()
        # Concurrent first builds produce the same immutable index.
        try:
            pending.rename(index)
        except FileExistsError:
            pass
    finally:
        pending.unlink(missing_ok=True)
    return index


def sample(location, sources):
    if not sources:
        return np.full((250, 250), np.nan, dtype="<f4"), []
    axis = np.arange(-249, 250, 2)
    east, north = (v.ravel() for v in np.meshgrid(axis, -axis))
    points = shapely.points(east, north)
    elevations = np.full(len(points), np.nan, dtype="<f4")
    detail = np.full(len(points), -1)
    area = np.full(len(points), np.inf)
    west, south, right, top = location.bounds(250)
    used = []
    for source in sources:
        bounds = envelope(source)
        if len(bounds) and (bounds[0] > right or bounds[1] > top or bounds[2] < west or bounds[3] < south):
            continue
        db = sqlite3.connect(terrain_index(source))
        contributed = False
        try:
            rows = db.execute("SELECT lod, triangles FROM patches WHERE east>=? AND north>=? AND west<=? AND south<=?",
                              (west, south, right, top))
            for lod, blob in rows:
                xyz = np.frombuffer(blob, dtype="<f8").reshape(-1, 3, 3)
                lat, lon = xyz[:, :, 0], xyz[:, :, 1]
                xyz = xyz[(lat.max(1) >= south) & (lat.min(1) <= top) & (lon.max(1) >= west) & (lon.min(1) <= right)]
                if not len(xyz):
                    continue
                xy = np.stack(((xyz[:, :, 1] - location.lon) * location.lon_scale,
                               (xyz[:, :, 0] - location.lat) * 110950), axis=-1)
                faces = shapely.polygons(xy)
                i, j = shapely.STRtree(faces).query(points, predicate="intersects")
                if not len(i):
                    continue
                a, b, c = xy[j].transpose(1, 0, 2)
                bx, by = (b-a).T
                cx, cy = (c-a).T
                determinant = bx*cy - by*cx
                size = np.abs(determinant)
                # Prefer the most detailed surveyed face where municipalities or LODs overlap.
                valid = (size > 1e-9) & ((lod > detail[i]) | ((lod == detail[i]) & (size < area[i])))
                selected = np.flatnonzero(valid)
                if not len(selected):
                    continue
                selected = selected[np.argsort(-size[selected], kind="stable")]
                i, j = i[selected], j[selected]
                dx, dy = east[i] - a[selected, 0], north[i] - a[selected, 1]
                u = (dx*cy[selected] - dy*cx[selected]) / determinant[selected]
                v = (bx[selected]*dy - by[selected]*dx) / determinant[selected]
                za, zb, zc = xyz[j, :, 2].T
                elevations[i] = za + u*(zb-za) + v*(zc-za)
                detail[i], area[i] = lod, size[selected]
                contributed = True
        finally:
            db.close()
        if contributed:
            used.append(source.url)
    return elevations.reshape(250, 250), used
