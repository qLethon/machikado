"""Validate the authored eye parts in the actual, single-mesh Runner GLB.

Run with the Python standard library: python Tools/Test/test_runner_eyes.py [runner.glb]
Or run inside an editable Runner scene: blender -b Tools/Art/Runner.blend
    --python-exit-code 1 -P Tools/Test/test_runner_eyes.py
Coordinates are glTF (X across, Y up, +Z toward the viewer). Distances below
are relative to the width of the individual eye, independent of actor scale.
"""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
import json
import math
from pathlib import Path
import struct
import sys


DEFAULT_MODEL = Path(__file__).resolve().parents[2] / "Content/District/FPS/runner.glb"
FACE = "Base | facial topology"
WHITES = "Base | curved eye whites"
EYE_PARTS = (FACE, WHITES, "Base | painted iris 1", "Base | painted iris -1",
             "Base | traced upper lash 0", "Base | traced upper lash 1")
RASTER_WIDTH, RASTER_HEIGHT = 96, 80
EYE_WIDTH_PIXELS = 74


def read_parts(path, verify_paint=False):
    data = path.read_bytes()
    size, chunk_type = struct.unpack_from("<II", data, 12)
    if data[:4] != b"glTF" or chunk_type != 0x4E4F534A:
        raise ValueError("Expected a binary glTF model")
    doc = json.loads(data[20:20 + size])
    blob = memoryview(data)[28 + size:]

    def accessor(index):
        item = doc["accessors"][index]
        view = doc["bufferViews"][item["bufferView"]]
        element = struct.Struct("<" + {"SCALAR": "", "VEC2": "2", "VEC3": "3"}[item["type"]]
                                + {5121: "B", 5123: "H", 5125: "I", 5126: "f"}[item["componentType"]])
        offset = view.get("byteOffset", 0) + item.get("byteOffset", 0)
        stride = view.get("byteStride", element.size)
        return [element.unpack_from(blob, offset + i * stride) for i in range(item["count"])]

    mesh = doc["meshes"][0]
    prim, = mesh["primitives"]
    positions = accessor(prim["attributes"]["POSITION"])
    indices = [i for i, in accessor(prim["indices"])]
    ranges = mesh.get("extras", {}).get("triangleRanges", {})
    parts = {}
    for name in EYE_PARTS:
        if name not in ranges:
            raise ValueError(f"Missing exported triangle range for {name}")
        first, count = ranges[name]
        if first < 0 or count < 1 or 3 * (first + count) > len(indices):
            raise ValueError(f"Invalid triangle range for {name}")
        parts[name] = [tuple(positions[j] for j in indices[i:i + 3])
                       for i in range(3 * first, 3 * (first + count), 3)]
    if verify_paint:
        if "_MAPWAR_LIGHTING" not in prim["attributes"]:
            raise ValueError("Runner is missing the Unreal portrait lighting channels")
        lighting = accessor(prim["attributes"]["_MAPWAR_LIGHTING"])
        uv = accessor(prim["attributes"]["TEXCOORD_0"])
        first, count = ranges[FACE]
        face_ids = set(indices[3 * first:3 * (first + count)])
        role, contact, cheek = zip(*(lighting[i] for i in face_ids))
        if not (min(role) > .5 and max(role) < .83 and max(contact) - min(contact) > .1
                and max(cheek) - min(cheek) > .5):
            raise ValueError("Face lighting lost its region, fringe contact or cheek coordinates")
        atlas = doc["bufferViews"][doc["images"][0]["bufferView"]]
        width, height = struct.unpack_from(">II", blob, atlas.get("byteOffset", 0) + 16)
        for name in ("Base | painted iris 1", "Base | painted iris -1"):
            first, count = ranges[name]
            u, v = zip(*(uv[i] for i in set(indices[3 * first:3 * (first + count)])))
            if (max(u) - min(u)) * width < 1024 or (max(v) - min(v)) * height < 900:
                raise ValueError(f"{name} no longer samples the full-size iris painting")
    return parts


def read_blender_scene():
    import bpy

    rig = bpy.context.scene.objects["Runner rig"].data
    pose = rig.pose_position
    parts = {}
    try:
        rig.pose_position = "REST"
        bpy.context.view_layer.update()
        graph = bpy.context.evaluated_depsgraph_get()
        for name in EYE_PARTS:
            obj = bpy.context.scene.objects[name].evaluated_get(graph)
            mesh = obj.to_mesh()
            try:
                mesh.calc_loop_triangles()
                world = (obj.matrix_world @ v.co for v in mesh.vertices)
                positions = [(p.x, p.z, -p.y) for p in world]
                parts[name] = [tuple(positions[i] for i in tri.vertices) for tri in mesh.loop_triangles]
            finally:
                obj.to_mesh_clear()
    finally:
        rig.pose_position = pose
        bpy.context.view_layer.update()
    return parts


def border(triangles):
    # UV seams can split indices at precisely the same spatial vertex.
    counts = Counter(tuple(sorted((a, b))) for tri in triangles for a, b in zip(tri, tri[1:] + tri[:1]))
    return [e for e, n in counts.items() if n == 1]


def rim_loop(edges):
    neighbors = defaultdict(list)
    for a, b in edges:
        neighbors[a].append(b)
        neighbors[b].append(a)
    if not neighbors or any(len(n) != 2 for n in neighbors.values()):
        raise ValueError("Sclera must have one closed aperture per eye")
    start = min(neighbors)
    points = [start]
    previous, current = start, neighbors[start][0]
    while current != start and len(points) <= len(neighbors):
        points.append(current)
        a, b = neighbors[current]
        previous, current = current, b if a == previous else a
    if len(points) != len(neighbors) or current != start:
        raise ValueError("Disconnected scleral aperture")
    return points


def lerp(a, b, t):
    return tuple(x + t * (y - x) for x, y in zip(a, b))


def segment_distance(p, a, b):
    v = tuple(y - x for x, y in zip(a, b))
    t = sum((c - x) * i for c, x, i in zip(p, a, v)) / max(1e-30, sum(i * i for i in v))
    return math.dist(p, lerp(a, b, max(0, min(1, t))))


def surface_at(tri, x, y):
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = tri
    u, v, s, t = bx - ax, by - ay, cx - ax, cy - ay
    det = u * t - v * s
    if abs(det) < 1e-13:
        return None
    dx, dy = x - ax, y - ay
    b, c = (dx * t - dy * s) / det, (u * dy - v * dx) / det
    if min(b, c, 1 - b - c) < -1e-6:
        return None
    return az + b * (bz - az) + c * (cz - az)


def depth_sampler(triangles, cell_size):
    cells = defaultdict(list)
    for tri in triangles:
        xs, ys, _ = zip(*tri)
        for x in range(math.floor(min(xs) / cell_size), math.floor(max(xs) / cell_size) + 1):
            for y in range(math.floor(min(ys) / cell_size), math.floor(max(ys) / cell_size) + 1):
                cells[x, y].append(tri)

    def depth(p):
        cell = math.floor(p[0] / cell_size), math.floor(p[1] / cell_size)
        hits = (surface_at(tri, p[0], p[1]) for tri in cells.get(cell, ()))
        return max((d for d in hits if d is not None), default=-math.inf)

    return depth


def close_to_ribbon(p, candidates, tolerance):
    for tri in candidates:
        if any(p[k] < min(v[k] for v in tri) - tolerance or
               p[k] > max(v[k] for v in tri) + tolerance for k in range(3)):
            continue
        depth = surface_at(tri, p[0], p[1])
        if depth is not None and abs(depth - p[2]) <= tolerance:
            return True
        if any(segment_distance(p, a, b) <= tolerance for a, b in zip(tri, tri[1:] + tri[:1])):
            return True
    return False


def sample_chain(chain, count):
    lengths = [math.dist(a, b) for a, b in zip(chain, chain[1:])]
    total = sum(lengths)
    for i in range(count):
        distance = total * i / (count - 1)
        for j, length in enumerate(lengths):
            if distance <= length or j == len(lengths) - 1:
                yield lerp(chain[j], chain[j + 1], distance / length)
                break
            distance -= length


def camera_depths(parts, center, width, yaw, pitch):
    # A small orthographic depth buffer per surface models occlusion by the face,
    # the iris and the lid. Hide hair so it cannot mask a detached outer corner.
    nx, ny = RASTER_WIDTH, RASTER_HEIGHT
    scale = EYE_WIDTH_PIXELS / width
    a, b = math.radians(yaw), math.radians(pitch)
    ca, sa, cb, sb = math.cos(a), math.sin(a), math.cos(b), math.sin(b)

    def project(p):
        x, y, z = (v - c for v, c in zip(p, center))
        depth = sa * x + ca * z
        return (nx / 2 + scale * (ca * x - sa * z),
                ny / 2 + scale * (cb * y - sb * depth), sb * y + cb * depth)

    screens = []
    for triangles in parts:
        buffer = [-math.inf] * (nx * ny)
        projected = {p: project(p) for tri in triangles for p in tri}
        for tri in triangles:
            q = tuple(projected[p] for p in tri)
            xs, ys, _ = zip(*q)
            if (xs[1] - xs[0]) * (ys[2] - ys[0]) <= (ys[1] - ys[0]) * (xs[2] - xs[0]):
                continue
            columns = range(max(0, math.ceil(min(xs))), min(nx - 1, math.floor(max(xs))) + 1)
            if not columns:
                continue
            for y in range(max(0, math.ceil(min(ys))), min(ny - 1, math.floor(max(ys))) + 1):
                for x in columns:
                    d = surface_at(q, x, y)
                    i = y * nx + x
                    if d is not None and d > buffer[i]:
                        buffer[i] = d
        screens.append(buffer)
    return screens


@dataclass
class View:
    opening: int
    iris: int
    outside: int
    offset: tuple
    span: float

    @property
    def exposure(self):
        return self.iris / max(1, self.opening)


def measure_view(depths, width):
    opening, iris = [], []
    outside = 0
    for index, (skin, white, pigment, lash) in enumerate(zip(*depths)):
        point = index % RASTER_WIDTH, index // RASTER_WIDTH
        if white > skin:
            opening.append(point)
        if pigment > max(skin, lash) and pigment >= white - .00001 * width:
            iris.append(point)
            outside += white <= skin
    if not iris or not opening:
        return View(len(opening), len(iris), outside, (0, 0), 0)
    # Subtract the apparent eye centre; a translating silhouette is natural as it turns.
    def center(points, axis):
        return sum(p[axis] for p in points) / len(points)
    offset = tuple((center(iris, k) - center(opening, k)) / EYE_WIDTH_PIXELS for k in (0, 1))
    span = (max(p[0] for p in iris) - min(p[0] for p in iris)) / EYE_WIDTH_PIXELS
    return View(len(opening), len(iris), outside, offset, span)


def lash_profile(depths, sign):
    # Measure the rendered ribbon, including occlusion, relative to the apparent
    # width of this eye. The original drawing tapers at the nose and carries
    # its strongest line over the outer part of the upper lid.
    ink = [0] * RASTER_WIDTH
    opening = set()
    for index, (skin, white, iris, lash) in enumerate(zip(*depths)):
        x = index % RASTER_WIDTH
        if white > skin:
            opening.add(x)
        if lash > max(skin, white, iris):
            ink[x] += 1
    if not opening:
        return 0., 0.
    left, right = min(opening), max(opening)
    width = right - left + 1
    columns = ink[left:right + 1]
    if sign < 0:
        columns.reverse()

    def thickness(start, end):
        band = columns[round(start * width):round(end * width)]
        return sum(band) / (width * max(1, len(band)))

    return thickness(.05, .25), thickness(.55, .88)


def check(parts):
    errors = []
    observations = {}
    whites = parts[WHITES]
    face = parts[FACE]
    skin_edges = border(face)
    edges = border(whites)
    midline = (min(p[0] for e in edges for p in e) + max(p[0] for e in edges for p in e)) / 2
    for sign, side in ((-1, "left"), (1, "right")):
        def on_side(p):
            return (p[0] - midline) * sign > 0
        rim = rim_loop([e for e in edges if all(on_side(v) for v in e)])
        shell = [tri for tri in whites if all(on_side(v) for v in tri)]
        iris = parts["Base | painted iris " + ("1" if sign < 0 else "-1")]
        lid = parts["Base | traced upper lash " + ("0" if sign < 0 else "1")]
        end = max(range(len(rim)), key=lambda i: rim[i][0])
        lower, upper = sorted((rim[:end + 1], [rim[0], *reversed(rim[end:])]),
                              key=lambda chain: sum(p[1] for p in chain) / len(chain))
        width = max(p[0] for p in rim) - min(p[0] for p in rim)
        center = tuple(sum(p[i] for p in rim) / len(rim) for i in range(3))
        # A turned-over triangle on the visible cap can vanish under backface culling.
        for name, triangles in (("sclera", shell), ("iris", iris)):
            if any((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
                   <= 0 for a, b, c in triangles):
                errors.append(f"{side}: folded or degenerate {name} triangles")
        nearby = [(a, b) for a, b in skin_edges if math.dist(a, center) < width]
        probes = list(sample_chain(rim + [rim[0]], 64))
        if not nearby or max(min(segment_distance(p, a, b) for a, b in nearby) for p in probes) > .006 * width:
            errors.append(f"{side}: gap between the face opening and the sclera")
        # The upper lid has to touch the socket all the way into both canthi.
        missing = sum(not close_to_ribbon(p, lid, .021 * width) for p in sample_chain(upper, 33))
        if missing:
            errors.append(f"{side}: lash detached from the upper rim at {missing}/33 samples")
        # The solid outer corner tapers along about a quarter of the lower rim.
        # Stop at the first gap so isolated lash tips do not count as solid liner.
        lower_from_temple = lower if sign < 0 else lower[::-1]
        lid_depth = depth_sampler(lid, width / 8)
        covered = 1.
        for i, p in enumerate(sample_chain(lower_from_temple, 51)):
            if not -.006 * width < lid_depth(p) - p[2] < .035 * width:
                covered = i / 50
                break
        if not .22 <= covered <= .32:
            errors.append(f"{side}: continuous outer liner covers {covered:.0%} of the lower rim")
        shell_depth = depth_sampler(shell, width / 8)
        face_depth = depth_sampler(face, width / 8)
        unsupported_lid = 0
        for p in {v for tri in lid for v in tri}:
            offset = p[2] - max(shell_depth(p), face_depth(p))
            if -.012 * width <= offset <= .042 * width:
                continue
            if not nearby or min(segment_distance(p, a, b) for a, b in nearby) > .042 * width:
                unsupported_lid += 1
        if unsupported_lid:
            errors.append(f"{side}: {unsupported_lid} lash vertices separated from the eyelid surface")
        # An iris may continue under the skin, but its exposed surface must be
        # supported by the sclera. A separate floating disc creates false parallax.
        unsupported = 0
        for p in {v for tri in iris for v in tri}:
            d = shell_depth(p)
            if -.004 * width <= p[2] - d <= .018 * width:
                continue
            # At a shared boundary, independently rounded float32 positions can
            # miss both adjacent triangles. Accept contact within 0.02% of eye width.
            if d == -math.inf and min(segment_distance(p, a, b) for a, b in edges) < .0002 * width:
                continue
            if face_depth(p) < p[2] - width * .001:
                unsupported += 1
        if unsupported:
            errors.append(f"{side}: {unsupported} exposed iris vertices off the scleral surface")
        previous = None
        for yaw, pitch in [(a, 0) for a in range(-70, 71, 5)] + [(0, -18), (0, 18)]:
            depths = camera_depths((face, shell, iris, lid), center, width, yaw, pitch)
            view = measure_view(depths, width)
            angle = f"{side} yaw {yaw} pitch {pitch}"
            if pitch == 0 and yaw in (0, sign * 35):
                inner, outer = lash_profile(depths, sign)
                if not (.11 <= outer <= .21 and outer - inner >= .035):
                    errors.append(f"{angle}: upper lash profile lost its outer weight or inner taper "
                                  f"(inner {inner:.1%}, outer {outer:.1%} of eye width)")
            if view.outside > max(3, view.iris * .025):
                errors.append(f"{angle}: iris outside the opening ({view.outside}/{view.iris} pixels)")
            # The far eye can naturally disappear behind the bridge of the nose.
            unobscured = yaw * sign >= 0 or abs(yaw) <= 30
            if unobscured and (view.opening < 45 or not .12 <= view.exposure <= .80):
                errors.append(f"{angle}: iris exposure {view.iris}/{view.opening}")
            # A 5-degree step should not jump the iris centre or width by a tenth of an eye.
            track = unobscured and pitch == 0 and view.opening >= 150
            if track and previous and (math.dist(view.offset, previous.offset) > .10
                                       or abs(view.span - previous.span) > .10):
                errors.append(f"{angle}: discontinuous iris motion or width since yaw {yaw - 5}")
            previous = view if track else None
            if view.opening >= 150:
                observations[sign, yaw, pitch] = view.exposure
    # Matched views of this neutral expression should expose similar amounts of iris.
    for (sign, yaw, pitch), fraction in observations.items():
        paired = observations.get((-sign, -yaw, pitch))
        if sign == 1 and paired is not None and abs(fraction - paired) > .10:
            errors.append(f"mirrored views at {yaw} degrees: iris exposure differs by {abs(fraction - paired):.1%}")
    return errors


if __name__ == "__main__":
    if "bpy" in sys.modules:
        parts = read_blender_scene()
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("model", type=Path, nargs="?", default=DEFAULT_MODEL)
        parts = read_parts(parser.parse_args().model, verify_paint=True)
    failures = check(parts)
    if failures:
        # Blender's --python-exit-code treats ordinary exceptions as script failures.
        raise ValueError("\n".join(failures))
    print("Runner eyes passed: socket seams, lash contact and silhouette, iris seating and 31 camera angles per eye")
