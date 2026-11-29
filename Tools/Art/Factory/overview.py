"""Render the selector's miniature directly from the exported geometry and UVs."""
import numpy as np
from PIL import Image, ImageDraw, ImageFilter


def render_overview(solids, ground, atlas, pavement, size=(1280, 460)):
    width, height = size
    solid_xyz = solids[:, :, :3]
    light = np.array([-.40, -.58, .84])
    light /= np.linalg.norm(light)
    # Project each raised part onto the pavement in floor texture space.
    floor_shadow = Image.new("L", (960, 640))
    draw = ImageDraw.Draw(floor_shadow)
    shadows = solid_xyz[:, :, :2] - solid_xyz[:, :, 2:] * light[:2] / light[2]
    shadows = ((shadows - [-48, 32]) * [10, -10]).round().astype(int)
    for polygon in shadows:
        draw.polygon([tuple(p) for p in polygon], fill=70)
    shadow = floor_shadow.filter(ImageFilter.GaussianBlur(1.3)).resize(pavement.size)
    floor = np.asarray(pavement, dtype=np.float32) * (1 - np.asarray(shadow)[:, :, None] / 255)
    textures = [floor.astype("uint8"), np.asarray(atlas)]

    geometry = np.concatenate((ground, solids))
    xyz = geometry[:, :, :3]
    camera = np.array([.23, -1., .64])
    camera /= np.linalg.norm(camera)
    right = np.array([-camera[1], camera[0], 0.])
    right /= np.linalg.norm(right)
    up = np.cross(camera, right)
    projected = xyz @ np.stack((right, -up), axis=1)
    lo, hi = projected.min(axis=(0, 1)), projected.max(axis=(0, 1))
    scale = min((width - 10) / (hi - lo)[0], (height - 10) / (hi - lo)[1])
    screen = (projected - (lo + hi) / 2) * scale + [width / 2, height / 2]
    depth = xyz @ camera
    heights = xyz[:, :, 2].mean(axis=1)
    normals = geometry[:, 0, 5:]
    visible = np.flatnonzero(normals @ camera > 0.0001)
    # Raise cool ambient at the skyline and use a warmer directional key.
    light_level = (.67 + .36 * np.maximum(0., normals @ light) +
                   .05 * np.minimum(1., np.maximum(0., heights) / 10.))
    background = np.linspace([32, 50, 57], [59, 78, 77], height, dtype="uint8")
    rgb = np.broadcast_to(background[:, None, :], (height, width, 3)).copy()
    zbuffer = np.full((height, width), -np.inf)
    for idx in visible:
        xy = screen[idx]
        x0, y0 = np.maximum([0, 0], np.floor(xy.min(0)).astype(int))
        x1, y1 = np.minimum([width, height], np.ceil(xy.max(0)).astype(int))
        edge_b, edge_c = xy[1] - xy[0], xy[2] - xy[0]
        det = edge_b[0] * edge_c[1] - edge_b[1] * edge_c[0]
        if abs(det) < .001 or x0 >= x1 or y0 >= y1:
            continue
        y, x = np.ogrid[y0:y1, x0:x1]
        dx, dy = x + .5 - xy[0, 0], y + .5 - xy[0, 1]
        b = (dx * edge_c[1] - dy * edge_c[0]) / det
        c = (dy * edge_b[0] - dx * edge_b[1]) / det
        a = 1 - b - c
        z = a * depth[idx, 0] + b * depth[idx, 1] + c * depth[idx, 2]
        target = zbuffer[y0:y1, x0:x1]
        mask = (a >= 0) & (b >= 0) & (c >= 0) & (z > target)
        if not mask.any():
            continue
        target[mask] = z[mask]
        uv = np.stack((a[mask], b[mask], c[mask]), axis=1) @ geometry[idx, :, 3:5]
        texture = textures[int(idx >= len(ground))]
        th, tw = texture.shape[:2]
        ix, iy = np.minimum((uv * [tw, th]).astype(int), [tw - 1, th - 1]).T
        rgb[y0:y1, x0:x1][mask] = np.clip(texture[iy, ix] * light_level[idx], 0, 255)
    return Image.fromarray(rgb)
