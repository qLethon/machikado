"""Shared test for a source image that can actually render on a selected building wall."""

import numpy as np
from lxml import etree
from survey_buildings import ring_uvs, texture_fragments, triangulate


def coordinates(loop):
    text = loop.findtext("{*}posList") or " ".join(p.text for p in loop.findall("{*}pos"))
    points = np.fromstring(text, sep=" ").reshape(-1, 3)
    return points[:-1] if len(points) and np.array_equal(points[0], points[-1]) else points


def textured_wall(poly, target, mode):
    if any(etree.QName(parent).localname == "RoofSurface" for parent in poly.iterancestors()):
        return False
    loops = poly.findall("{*}exterior/{*}LinearRing") + poly.findall("{*}interior/{*}LinearRing")
    llh = [coordinates(loop) for loop in loops]
    if not llh or any(len(ring) < 3 for ring in llh):
        return False
    uv = ring_uvs(target, loops, llh)
    if uv is None:
        return False
    lat, lon, _ = llh[0][0]
    metres = 111320 * np.cos(np.radians(lat))
    rings = [np.column_stack(((r[:, 1] - lon) * metres, (r[:, 0] - lat) * 110950, r[:, 2])) for r in llh]
    tri = triangulate(rings)
    if tri is None or abs(tri[2][2]) >= .75:
        return False
    triangles = uv[tri[1]].reshape(-1, 3, 2)
    for points in triangles:
        a, b = points[1:] - points[0]
        if abs(a[0] * b[1] - a[1] * b[0]) < 1e-15:
            continue
        if (points >= 0).all() and (points <= 1).all():
            return True
        fragment = np.column_stack((np.zeros((3, 3)), points))
        for part, covered in texture_fragments(fragment, mode):
            a, b = part[1:, 3:5] - part[0, 3:5]
            if covered and abs(a[0] * b[1] - a[1] * b[0]) > 1e-15:
                return True
    return False


def permits_wall_images(building, lod):
    # PLATEAU appearance source 5 is synthetic, 99 is uncreated.
    sources = building.findall(f".//{{*}}appearanceSrcDescLod{lod}")
    return not sources or any((entry.text or "").strip() not in ("5", "99") for entry in sources)
