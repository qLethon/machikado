"""Shared builder for map-builder stage presets.

A stage is a finished backdrop plus an empty build surface: the room, garden or
diorama around the play area is modelled here, and the player places props on
the surface in the map builder. Each stage writes a district folder the game
already loads (district.mesh, district.nav, district.json, chart.png, and
Facades/Kannai_<n>.jpg for its materials) plus stage.json for the builder.

Units are game metres, +Z up, +X east, +Y north; the runner is 1.55 m tall and
real objects are enlarged TOY_SCALE (10) times. Every material is one batch
after district::materialCount with its own colour sheet; a sheet tiles every
`tile` metres. Colour comes from CC0 photos (Tools/Art/Stages/sources.json),
multiplied by their ambient occlusion where Poly Haven provides it, or from a
flat generated colour when no photo fits.

The build surface is written twice: once as the walkable contact layer
(district batch 0, flagged u=-2 so it is not drawn) and once as a drawn batch.

Boundary: "wall" keeps bodies inside (the navigation grid and solid walls),
"fall" lets them step off; a hazard box over the floor below then eliminates
them (district.json "hazards", 9999 damage on touch).
"""
import json
import struct
import zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
VENDOR = HERE / "Vendor"
MATERIAL_COUNT = 9
GRID = 60  # minimum navigation reach; each stage widens it to cover its geometry
AO_STRENGTH = 0.6
TOY_SCALE = 50.0  # Toy Wars' ~3 cm figures: real metres x50 (see README.md)
QUAD = np.array([[0, 1, 2], [0, 2, 3]])


def photo_sheet(asset_id):
    folder = VENDOR / asset_id
    colour = np.asarray(Image.open(folder / "diffuse.jpg").convert("RGB"), dtype=np.float32) / 255
    if (folder / "ao.jpg").exists():
        ao = Image.open(folder / "ao.jpg").convert("L").resize(colour.shape[1::-1], Image.Resampling.LANCZOS)
        colour *= (1 - AO_STRENGTH + AO_STRENGTH * np.asarray(ao, dtype=np.float32)[..., None] / 255)
    return Image.fromarray(np.clip(colour * 255 + .5, 0, 255).astype(np.uint8))


def graded(sheet, target_rgb, keep):
    """Recolour a photo to target_rgb on average while keeping `keep` of its relative light and dark."""
    rgb = np.asarray(sheet, dtype=np.float32)
    luma = rgb @ [.299, .587, .114]
    detail = 1 + keep * (luma / max(luma.mean(), 1) - 1)
    return Image.fromarray(np.clip(np.asarray(target_rgb, np.float32) * detail[..., None], 0, 255).astype(np.uint8))


def flat_sheet(rgb):
    return Image.new("RGB", (8, 8), rgb)


# Generated sheets for surfaces with no fitting CC0 photo. Each is deterministic.
def _noise(size, scale, seed):
    rng = np.random.default_rng(seed)
    small = rng.random((max(2, size // scale),) * 2).astype(np.float32)
    return np.asarray(Image.fromarray((small * 255).astype(np.uint8)).resize((size, size), Image.Resampling.BICUBIC),
                      dtype=np.float32) / 255


def checker_sheet(a, b, cells=2, size=1024, grout=(0, 0, 0), grout_px=0):
    """`cells` x `cells` squares alternating a and b; one sheet tile spans them all."""
    y, x = np.mgrid[0:size, 0:size] * cells // size
    rgb = np.where(((x + y) % 2 == 0)[..., None], a, b).astype(np.float32)
    if grout_px:
        cell = size // cells
        yy, xx = np.mgrid[0:size, 0:size] % cell
        line = (xx < grout_px) | (yy < grout_px)
        rgb[line] = grout
    rgb *= (.94 + .06 * _noise(size, 64, 7))[..., None]
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


def stripe_sheet(colours, size=512, axis=0):
    """Equal bands of the given colours across one tile, softly shaded like inflated vinyl."""
    bands = np.arange(size) * len(colours) // size
    rgb = np.asarray(colours, np.float32)[bands]
    shade = .86 + .14 * np.sin(np.linspace(0, np.pi * len(colours), size)) ** 2
    rgb = rgb * shade[:, None]
    img = np.repeat(rgb[None], size, 0) if axis == 0 else np.repeat(rgb[:, None], size, 1)
    return Image.fromarray(np.clip(img, 0, 255).astype(np.uint8))


def water_sheet(size=1024, deep=(46, 136, 190), light=(150, 214, 236)):
    """Pool water: deep blue with soft caustic ripples."""
    n = _noise(size, 48, 3) + .5 * _noise(size, 16, 4)
    ripple = np.clip(1 - np.abs(np.sin(n * 9.0)) * 1.6, 0, 1) ** 3
    rgb = np.asarray(deep, np.float32) + ripple[..., None] * (np.asarray(light, np.float32) - deep)
    return Image.fromarray(rgb.astype(np.uint8))


def pegboard_sheet(size=1024, board=(150, 104, 62), holes=6, tools=True):
    """Hardboard with a hole grid and a few dark tool silhouettes (one tile = one board)."""
    img = Image.new("RGB", (size, size), board)
    draw = ImageDraw.Draw(img)
    step = size // (holes * 4)
    for y in range(step // 2, size, step):
        for x in range(step // 2, size, step):
            draw.ellipse((x - 3, y - 3, x + 3, y + 3), fill=(70, 48, 30))
    if tools:
        ink = (52, 56, 62)
        draw.rectangle((140, 180, 170, 560), fill=ink); draw.rectangle((110, 160, 200, 230), fill=ink)    # hammer
        draw.rectangle((330, 200, 350, 640), fill=ink); draw.polygon([(320, 640), (360, 640), (340, 720)], fill=ink)  # screwdriver
        draw.ellipse((520, 200, 640, 320), outline=ink, width=22); draw.rectangle((570, 300, 592, 700), fill=ink)  # wrench
        draw.rectangle((760, 220, 900, 250), fill=ink); draw.rectangle((760, 250, 790, 640), fill=ink)    # saw back
    arr = np.asarray(img, np.float32) * (.92 + .08 * _noise(size, 32, 9))[..., None]
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))


def mat_sheet(size=2048, field=(244, 206, 86), rim=(110, 192, 226), rim_frac=.07):
    """A play mat: one colour field with a broad rim of another (one tile spans the mat)."""
    y, x = np.mgrid[0:size, 0:size] / size
    edge = np.minimum(np.minimum(x, 1 - x), np.minimum(y, 1 - y))
    rgb = np.where((edge < rim_frac)[..., None], rim, field).astype(np.float32)
    rgb *= (.95 + .05 * _noise(size, 96, 11))[..., None]
    return Image.fromarray(rgb.astype(np.uint8))


def hedge_sheet(size=1024):
    """Clipped hedge: dark greens with leafy speckle."""
    n = _noise(size, 8, 21) * .6 + _noise(size, 40, 22) * .4
    rgb = np.asarray((48, 104, 44), np.float32) * (.7 + .55 * n)[..., None]
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


def road_sheet(size=1024, asphalt=(88, 92, 98), line=(242, 236, 214)):
    """One road tile along v: grained asphalt with a dashed centre line."""
    rgb = np.asarray(asphalt, np.float32) * (.9 + .2 * _noise(size, 6, 31))[..., None]
    x0, x1 = size // 2 - size // 64, size // 2 + size // 64
    rgb[: size // 2, x0:x1] = line
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


def rect_poly(x0, y0, x1, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


def circle_poly(cx, cy, r, sides=48):
    a = np.linspace(0, 2 * np.pi, sides, endpoint=False)
    return [(cx + r * np.cos(t), cy + r * np.sin(t)) for t in a]


def regular_poly(cx, cy, apothem, sides=8):
    """A regular polygon measured across its flats (an octagon table, say)."""
    r = apothem / np.cos(np.pi / sides)
    a = np.linspace(0, 2 * np.pi, sides, endpoint=False) + np.pi / sides
    return [(cx + r * np.cos(t), cy + r * np.sin(t)) for t in a]


def _area(poly):
    p = np.asarray(poly, np.float64)
    return .5 * np.sum(p[:, 0] * np.roll(p[:, 1], -1) - np.roll(p[:, 0], -1) * p[:, 1])


def ccw(poly):
    return list(poly) if _area(poly) > 0 else list(poly)[::-1]


def triangulate(poly):
    """Ear clipping for a simple polygon; returns its counter-clockwise points and index triples."""
    pts = np.asarray(ccw(poly), np.float64)
    idx = list(range(len(pts)))
    out = []

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    for _ in range(10000):
        if len(idx) <= 3:
            break
        for k in range(len(idx)):
            i, j, l = idx[k - 1], idx[k], idx[(k + 1) % len(idx)]
            a, b, c = pts[i], pts[j], pts[l]
            if cross(a, b, c) <= 1e-12:
                continue
            if any(cross(a, b, pts[m]) >= 0 and cross(b, c, pts[m]) >= 0 and cross(c, a, pts[m]) >= 0
                   for m in idx if m not in (i, j, l)):
                continue
            out.append((i, j, l))
            idx.pop(k)
            break
    out.append(tuple(idx))
    return pts, out


def inside(poly, x, y, margin=0.0):
    """Point in polygon, at least `margin` from every edge."""
    p = np.asarray(poly, np.float64)
    q = np.roll(p, -1, axis=0)
    straddle = (p[:, 1] > y) != (q[:, 1] > y)
    at_x = (q[:, 0] - p[:, 0]) * (y - p[:, 1]) / np.where(straddle, q[:, 1] - p[:, 1], 1) + p[:, 0]
    if np.count_nonzero(straddle & (x < at_x)) % 2 == 0:
        return False
    d = q - p
    t = np.clip(((x - p[:, 0]) * d[:, 0] + (y - p[:, 1]) * d[:, 1]) / np.maximum((d ** 2).sum(1), 1e-12), 0, 1)
    nearest = p + d * t[:, None]
    return np.min(np.hypot(nearest[:, 0] - x, nearest[:, 1] - y)) >= margin


PROPS = ROOT / "Content/District/Props"


def read_prop(prop_id):
    """The converted prop's batches (after materialCount) and their colour sheets."""
    data = (PROPS / prop_id / "prop.mesh").read_bytes()
    raw = zlib.decompress(data[8:])
    count, = struct.unpack_from("<I", raw, 4)
    pos, batches = 8, []
    for _ in range(count):
        n, = struct.unpack_from("<I", raw, pos)
        pos += 4
        batches.append(np.frombuffer(raw, "<f4", n * 8, pos).reshape(-1, 3, 8).copy())
        pos += n * 32
    sheets = [Image.open(PROPS / prop_id / "Facades" / f"Kannai_{i}.jpg").convert("RGB")
              for i in range(len(batches) - MATERIAL_COUNT)]
    return batches[MATERIAL_COUNT:], sheets


class Stage:
    @staticmethod
    def vendor(asset_id, name):
        return VENDOR / asset_id / name

    def __init__(self, stage_id, name):
        self.id, self.name = stage_id, name
        self.materials = {}  # key -> (sheet image, tile metres)
        self.parts = {}      # key -> list of (N,3,8) triangles
        self.surface = None
        self.hazards = []
        self.boundary = "wall"
        self.walks = []           # extra walkable tops (polygon, z, material, uv), e.g. floats, chair seats
        self.pads = []
        self.surface_walkable = True

    def material(self, key, sheet, tile):
        self.materials[key] = (sheet, float(tile))

    def quad(self, key, corners, uv=None):
        """Add a quad (4 points, counter-clockwise seen from its front)."""
        corners = np.asarray(corners, dtype=np.float64)
        normal = np.cross(corners[1] - corners[0], corners[2] - corners[0])
        if np.linalg.norm(normal) < 1e-9:  # A zero-thickness side has nothing to draw.
            return
        normal /= np.linalg.norm(normal)
        if uv is None:  # Planar mapping in metres along the quad's own edges.
            tile = self.materials[key][1]
            u_axis = corners[1] - corners[0]
            u_axis /= np.linalg.norm(u_axis)
            v_axis = np.cross(normal, u_axis)
            rel = corners - corners[0]
            origin = corners[0] @ np.array([u_axis, v_axis]).T
            uv = (rel @ np.array([u_axis, -v_axis]).T + origin * [1, -1]) / tile
        uv = np.asarray(uv, dtype=np.float64)
        rows = np.concatenate([corners, uv, np.broadcast_to(normal, (4, 3))], axis=1)[QUAD]
        self.parts.setdefault(key, []).append(rows.astype(np.float32))

    def box(self, key, lo, hi, faces="nsewtb", top=None):
        (x0, y0, z0), (x1, y1, z1) = lo, hi
        sides = {
            "t": [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)],
            "b": [(x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0)],
            "s": [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)],
            "n": [(x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1)],
            "w": [(x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)],
            "e": [(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)],
        }
        for face in faces:
            self.quad(top if face == "t" and top else key, sides[face])

    def build_surface(self, key, x0, y0, x1, y1, z, walkable=True):
        """A rectangular build surface; see build_surface_poly."""
        self.build_surface_poly(key, [rect_poly(x0, y0, x1, y1)], z, walkable)

    def build_surface_poly(self, key, polygons, z, walkable=True, uv=None):
        """The empty plane(s) players build on: one or more polygons at height z
        (a number, or one height per polygon when furniture of different heights
        is pushed together). Walkable unless it is, say, water. uv(x, y) maps a
        sheet once across a mat; otherwise the material tiles in metres.

        The stage must not draw these tops itself: write() draws them, so the
        drawn copies of everything walkable can be the mesh's last batches."""
        heights = list(z) if isinstance(z, (list, tuple)) else [z] * len(polygons)
        self.surface = {"key": key, "uv": uv, "parts": [(ccw(p), float(h)) for p, h in zip(polygons, heights)]}
        self.surface_walkable = walkable

    def walk_surface(self, key, x0, y0, x1, y1, z):
        """A rectangular top bodies can stand on besides the build surface (a float, a chair seat)."""
        self.walk_poly(key, rect_poly(x0, y0, x1, y1), z)

    def walk_poly(self, key, poly, z, uv=None):
        self.walks.append((ccw(poly), float(z), key, uv))

    def jump_pad(self, x, y, z, landing, radius=2.5):
        """A launch pad on a walkable top at (x, y, z) that lands on `landing` (the game's jump_pads)."""
        self.pads.append({"center": [round(x, 3), round(y, 3), round(z + .08, 3)],
                          "landing": [round(v, 3) for v in landing], "radius": radius})
        if "pad" not in self.materials:
            self.material("pad", flat_sheet((255, 206, 60)), 10)
            self.material("pad_rim", flat_sheet((56, 60, 70)), 10)
        self.prism("pad_rim", x, y, z, z + .06, radius + .3, sides=24)
        self.prism("pad", x, y, z + .06, z + .08, radius, sides=24)
        # An arrow on the pad points to the landing.
        dx, dy = landing[0] - x, landing[1] - y
        n = max(np.hypot(dx, dy), 1e-6)
        dx, dy = dx / n, dy / n
        px, py = -dy, dx
        tip = (x + dx * radius * .8, y + dy * radius * .8, z + .09)
        base = [(x - dx * radius * .2 + px * radius * .45, y - dy * radius * .2 + py * radius * .45, z + .09),
                (x - dx * radius * .2 - px * radius * .45, y - dy * radius * .2 - py * radius * .45, z + .09)]
        a, b = base
        upward = (b[0] - a[0]) * (tip[1] - a[1]) - (b[1] - a[1]) * (tip[0] - a[0]) > 0
        self._fan("pad_rim", *((a, b, tip) if upward else (b, a, tip)))

    def polygon(self, key, poly, z, up=True, uv=None):
        """A flat polygon at height z facing up (or down); planar UVs in metres unless uv(x, y) is given."""
        pts, tris = triangulate(poly)
        for t in tris:
            corners = [(pts[i][0], pts[i][1], z) for i in (t if up else t[::-1])]
            if uv:
                self._fan_uv(key, corners, [uv(x, y) for x, y, _ in corners])
            else:
                self._fan(key, *corners)

    def _fan_uv(self, key, corners, uvs):
        pts = np.array(corners, np.float64)
        n = np.cross(pts[1] - pts[0], pts[2] - pts[0])
        if np.linalg.norm(n) < 1e-9:
            return
        n /= np.linalg.norm(n)
        self.parts.setdefault(key, []).append(
            np.concatenate([pts, np.asarray(uvs, np.float64), np.broadcast_to(n, (3, 3))], axis=1)[None].astype(np.float32))

    def slab(self, key, poly, z0, z1, top=None, bottom=True):
        """An extruded polygon: sides in `key`, an optional top in `top`, and a bottom."""
        p = ccw(poly)
        for i in range(len(p)):
            (ax, ay), (bx, by) = p[i], p[(i + 1) % len(p)]
            self.quad(key, [(ax, ay, z0), (bx, by, z0), (bx, by, z1), (ax, ay, z1)])
        if top:
            self.polygon(top, p, z1)
        if bottom:
            self.polygon(key, p, z0, up=False)

    def prism(self, key, cx, cy, z0, z1, r, sides=8, top=True, r_top=None):
        """An upright n-sided prism (or frustum when r_top differs): silos, trunks, chimneys."""
        r_top = r if r_top is None else r_top
        angles = np.linspace(0, 2 * np.pi, sides, endpoint=False) + np.pi / sides
        lo = [(cx + r * np.cos(a), cy + r * np.sin(a), z0) for a in angles]
        hi = [(cx + r_top * np.cos(a), cy + r_top * np.sin(a), z1) for a in angles]
        for i in range(sides):
            j = (i + 1) % sides
            self.quad(key, [lo[i], lo[j], hi[j], hi[i]])
        if top and r_top > 0:
            for i in range(sides):
                j = (i + 1) % sides
                c = (cx, cy, z1)
                self._fan(key, c, hi[i], hi[j])

    def _fan(self, key, a, b, c):
        pts = np.array([a, b, c], np.float64)
        n = np.cross(pts[1] - pts[0], pts[2] - pts[0])
        if np.linalg.norm(n) < 1e-9:
            return
        n /= np.linalg.norm(n)
        uv = pts[:, :2] / self.materials[key][1]
        self.parts.setdefault(key, []).append(
            np.concatenate([pts, uv, np.broadcast_to(n, (3, 3))], axis=1)[None].astype(np.float32))

    def prop(self, prop_id, x, y, z=0.0, yaw_deg=0.0, scale=1.0):
        """Place a converted preset (Content/District/Props) as part of the backdrop."""
        batches, sheets = read_prop(prop_id)
        c, s_ = np.cos(np.radians(yaw_deg)), np.sin(np.radians(yaw_deg))
        rot = np.array([[c, -s_, 0], [s_, c, 0], [0, 0, 1]], np.float32)
        for n, (tris, sheet) in enumerate(zip(batches, sheets)):
            key = f"prop:{prop_id}:{n}"
            if key not in self.materials:
                self.material(key, sheet, 1)
            out = tris.copy()
            out[..., :3] = tris[..., :3] @ rot.T * scale + [x, y, z]
            out[..., 5:] = tris[..., 5:] @ rot.T
            self.parts.setdefault(key, []).append(out)

    def room(self, hx, hy, height, wall, floor, ceiling, window=None, view=None, view_distance=30.0):
        """Floor, ceiling and four inward walls; `window` = (x0, x1, z0, z1) cut in the north wall."""
        self.quad(floor, [(-hx, -hy, 0), (hx, -hy, 0), (hx, hy, 0), (-hx, hy, 0)])
        self.quad(ceiling, [(-hx, hy, height), (hx, hy, height), (hx, -hy, height), (-hx, -hy, height)])
        self.quad(wall, [(-hx, -hy, 0), (-hx, hy, 0), (-hx, hy, height), (-hx, -hy, height)])
        self.quad(wall, [(hx, hy, 0), (hx, -hy, 0), (hx, -hy, height), (hx, hy, height)])
        self.quad(wall, [(hx, -hy, 0), (-hx, -hy, 0), (-hx, -hy, height), (hx, -hy, height)])
        north = lambda xa, xb, za, zb: self.quad(wall, [(xa, hy, za), (xb, hy, za), (xb, hy, zb), (xa, hy, zb)])
        if not window:
            north(-hx, hx, 0, height)
            return
        wx0, wx1, wz0, wz1 = window
        north(-hx, wx0, 0, height)
        north(wx1, hx, 0, height)
        north(wx0, wx1, 0, wz0)
        north(wx0, wx1, wz1, height)
        if view:  # The outdoor picture stands view_distance outside, so it shifts a little with the eye.
            far, half_w, mid = hy + view_distance, (wx1 - wx0) * 1.3, (wz0 + wz1) / 2   # the window frames most of it
            w, h = self.materials[view][0].size
            half_h = half_w * h / w   # keep the picture's own aspect
            self.quad(view, [(-half_w, far, mid - half_h), (half_w, far, mid - half_h),
                             (half_w, far, mid + half_h), (-half_w, far, mid + half_h)],
                      uv=[(0, 1), (1, 1), (1, 0), (0, 0)])

    def window_frame(self, key, hy, window, depth=1.0, bars=True):
        wx0, wx1, wz0, wz1 = window
        self.box(key, (wx0 - .8, hy - .6, wz0 - .5), (wx1 + .8, hy + depth, wz0), faces="tsnew")
        for x in (wx0 - .8, wx1):
            self.box(key, (x, hy - .3, wz0), (x + .8, hy + depth, wz1), faces="sew")
        self.box(key, (wx0 - .8, hy - .3, wz1), (wx1 + .8, hy + depth, wz1 + .8), faces="sbew")
        if bars:
            mid_x, mid_z = (wx0 + wx1) / 2, (wz0 + wz1) / 2
            self.box(key, (mid_x - .25, hy + depth - .4, wz0), (mid_x + .25, hy + depth, wz1), faces="sew")
            self.box(key, (wx0, hy + depth - .4, mid_z - .25), (wx1, hy + depth, mid_z + .25), faces="stb")

    def table(self, top_key, frame_key, x0, y0, x1, y1, z, thick=.6, leg=1.6, apron=1.2, shelf_z=2.4, faces_against=""):
        """A worktable whose top (x0..x1, y0..y1 at height z) is the build surface."""
        self.box(frame_key, (x0, y0, z - thick), (x1, y1, z), faces="".join(f for f in "nsewb" if f not in faces_against))
        self.build_surface(top_key, x0, y0, x1, y1, z)
        for (ax0, ay0, ax1, ay1) in [(x0 + .8, y0 + .8, x1 - .8, y0 + 1.4), (x0 + .8, y1 - 1.4, x1 - .8, y1 - .8),
                                     (x0 + .8, y0 + .8, x0 + 1.4, y1 - .8), (x1 - 1.4, y0 + .8, x1 - .8, y1 - .8)]:
            self.box(frame_key, (ax0, ay0, z - thick - apron), (ax1, ay1, z - thick), faces="nsewb")
        for lx in (x0 + .8 + leg / 2, x1 - .8 - leg / 2):
            for ly in (y0 + .8 + leg / 2, y1 - .8 - leg / 2):
                self.box(frame_key, (lx - leg / 2, ly - leg / 2, 0), (lx + leg / 2, ly + leg / 2, z - thick - apron), faces="nsew")
        if shelf_z:
            self.box(frame_key, (x0 + 1.6, y0 + 1.6, shelf_z), (x1 - 1.6, y1 - 1.6, shelf_z + .5))

    def hazard(self, lo, hi, damage=9999):
        self.hazards.append({"min": list(lo), "max": list(hi), "damage": damage})

    # Output -------------------------------------------------------------
    def write(self, extra_manifest=None, *, out=None):
        if out is None:
            out = ROOT / "Content/District/Stages" / self.id
        (out / "Facades").mkdir(parents=True, exist_ok=True)
        for old in (out / "Facades").glob("Kannai_*.jpg"):
            old.unlink()
        key, parts, surface_uv = self.surface["key"], self.surface["parts"], self.surface["uv"]
        polygons = [poly for poly, _ in parts]
        # Every walkable top is drawn into a "<material>@walk" batch, and those
        # batches come last: the loader counts the contact triangles back from
        # the end and leaves exactly that many drawn floor triangles out of the
        # solid collision. Everything else (props included) stays solid.
        walkable = ([(poly, z, key, surface_uv) for poly, z in parts] if self.surface_walkable else []) + self.walks
        if not self.surface_walkable:
            for poly, z in parts:
                self.polygon(key, poly, z, uv=surface_uv)
        walk_keys = []
        for poly, z, mat, uv in walkable:
            walk_key = mat + "@walk"
            if walk_key not in self.materials:
                self.materials[walk_key] = self.materials[mat]
                walk_keys.append(walk_key)
            self.polygon(walk_key, poly, z, uv=uv)
        contact_tris = []
        for poly, wz, _, _ in walkable:
            pts, tris = triangulate(poly)
            for t in tris:
                rows = np.zeros((3, 8), np.float32)
                rows[:, :2], rows[:, 2], rows[:, 7] = pts[list(t)], wz, 1
                contact_tris.append(rows)
        contact = np.stack(contact_tris)
        contact[..., 3] = -2  # Walkable only; the drawn copies are the final batches.
        keys = [k for k in self.materials if k in self.parts and k not in walk_keys] + walk_keys
        batches = [np.concatenate(self.parts[k]) for k in keys]
        assert sum(len(self.parts[k]) and len(np.concatenate(self.parts[k])) for k in walk_keys) == len(contact)
        self.grid = self.grid_size(batches)
        for n, k in enumerate(keys):
            self.materials[k][0].save(out / "Facades" / f"Kannai_{n}.jpg", quality=95, subsampling=0)
        blocks = [contact] + [np.empty((0, 3, 8), np.float32)] * (MATERIAL_COUNT - 1) + batches
        raw = bytearray(struct.pack("<4sI", b"MW04", len(blocks)))
        for block in blocks:
            raw += struct.pack("<I", len(block) * 3) + block.astype("<f4").tobytes()
        (out / "district.mesh").write_bytes(struct.pack("<4sI", b"MWZ4", len(raw)) + zlib.compress(bytes(raw), 9))
        cells, elev = self.navigation()
        (out / "district.nav").write_bytes(struct.pack("<4sI", b"MWN3", self.grid) + cells.tobytes() + elev.tobytes())
        self.chart(cells).save(out / "chart.png")
        manifest = {
            "name": self.name,
            "playable_metres": [round(float(np.ptp(np.concatenate(polygons)[:, 0])), 2),
                                round(float(np.ptp(np.concatenate(polygons)[:, 1])), 2)],
            "hazards": self.hazards,
            "jump_pads": self.pads,
            "stage": {
                "id": self.id,
                "build_surface": [{"polygon": [[round(x, 3), round(y, 3)] for x, y in p], "z": pz} for p, pz in parts],
                "boundary": self.boundary,
                "walkable": [{"polygon": [[round(x, 3), round(y, 3)] for x, y in p], "z": wz} for p, wz, _, _ in walkable],
                "grid_cells": self.grid,
                "materials": {k: {"sheet": f"Facades/Kannai_{n}.jpg", "tile_m": self.materials[k][1]}
                              for n, k in enumerate(keys)},
            },
            **(extra_manifest or {}),
        }
        (out / "district.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        triangles = sum(len(b) for b in batches) + len(contact)
        print(f"{self.id}: {triangles} triangles, {len(keys)} sheets, {int((cells == 2).sum())} walkable cells, "
              f"+-{self.grid} m -> {out}")
        return out

    @staticmethod
    def grid_size(batches):
        """Cells of 2 m reach +-grid m; cover every vertex (the loader accepts up to 250 m)."""
        reach = max(float(np.abs(b[..., :2]).max()) for b in batches if len(b))
        grid = int(np.ceil(reach)) + 2
        if grid > 250:
            raise ValueError(f"stage reaches {reach:.0f} m; the district allows 250 m")
        return max(60, grid)

    def navigation(self, *, include_walks=True):
        """Walkable cells are 2 m cells whose centre lies at least 0.6 m inside a walkable polygon."""
        polygons = [(p, z) for p, z in self.surface["parts"]] if self.surface_walkable else []
        if include_walks:
            polygons += [(p, z) for p, z, _, _ in self.walks]
        g = self.grid
        cells = np.zeros((g, g), np.uint8)
        elev = np.zeros((g, g), "<f4")
        for poly, wz in polygons:
            xs, ys = [q[0] for q in poly], [q[1] for q in poly]
            for row in range(max(0, int((g - max(ys)) // 2) - 1), min(g, int((g - min(ys)) // 2) + 2)):
                for col in range(max(0, int((min(xs) + g) // 2) - 1), min(g, int((max(xs) + g) // 2) + 2)):
                    cx, cy = 2 * col + 1 - g, g - 1 - 2 * row
                    if inside(poly, cx, cy, .6):  # body radius .36 m plus a margin
                        cells[row, col], elev[row, col] = 2, wz
        return cells, elev

    def chart(self, cells, size=1200):
        """Overhead map: the build surface in its material's mean colour on the room's floor colour."""
        image = Image.new("RGB", (size, size), "#2b3138")
        draw = ImageDraw.Draw(image)
        key = self.surface["key"]
        g = self.grid
        to_px = lambda x, y: ((x + g) * size / (2 * g), (g - y) * size / (2 * g))
        mean = tuple(int(c) for c in np.asarray(self.materials[key][0].resize((1, 1))).reshape(3))
        if mean == (139, 182, 191):  # The colour the loader reads as impassable water.
            mean = (140, 182, 191)
        for poly, _ in self.surface["parts"]:
            draw.polygon([to_px(x, y) for x, y in poly], fill=mean, outline="#f4efe2", width=4)
        for poly, _, _, _ in self.walks:
            draw.polygon([to_px(x, y) for x, y in poly], fill="#e8e2d2", outline="#f4efe2", width=3)
        return image
