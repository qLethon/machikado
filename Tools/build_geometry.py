"""Geometry shared by the survey and streaming tile district builders."""

from shapely.geometry.polygon import orient
import numpy as np


SIDE = 500


def terrain_mesh(ground):
    # Match every two-metre navigation sample, with a one-metre rim at the district edge.
    axis = np.r_[-250, np.arange(-249, 250, 2), 250]
    x, y = (v.ravel() for v in np.meshgrid(axis, axis))
    row, col = np.clip((249-y)//2, 0, 249), np.clip((x+249)//2, 0, 249)
    dz_south, dz_east = np.gradient(ground, 2)
    normals = np.column_stack((-dz_east[row,col], dz_south[row,col], np.ones(len(x))))
    normals /= np.linalg.norm(normals, axis=1)[:, None]
    vertices = np.column_stack((x, y, ground[row,col], (x+250)/500, (250-y)/500, normals))
    i = np.arange(len(x)).reshape(len(axis), len(axis))[:-1, :-1].ravel()
    width = len(axis)
    return vertices[(i[:, None] + [0, 1, width+1, 0, width+1, width]).ravel()].astype("<f4")


def pieces(shape):
    if shape.geom_type == "Polygon" and shape.area > 0.3:
        yield orient(shape, sign=1)
    elif hasattr(shape, "geoms"):
        for p in shape.geoms:
            yield from pieces(p)


def pix(x, y, n):
    return ((x / SIDE + 0.5) * n, (0.5 - y / SIDE) * n)


def paint(draw, shape, n, color, hole=None):
    draw.polygon([pix(x, y, n) for x, y in shape.exterior.coords], fill=color)
    for interior in shape.interiors:
        draw.polygon([pix(x, y, n) for x, y in interior.coords], fill=color if hole is None else hole)


