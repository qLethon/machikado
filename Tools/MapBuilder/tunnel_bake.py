"""Apply the Builder's compiled convex cuts to the exported district."""

import math
import struct

VERTEX = struct.Struct("<8f")


def numbers(value, count, magnitude):
    if (
        not isinstance(value, list)
        or len(value) != count
        or not all(
            type(v) in (int, float) and math.isfinite(v) and abs(v) <= magnitude
            for v in value
        )
    ):
        raise ValueError("Invalid tunnel geometry")
    return value


def parse_tunnels(doc):
    geometry = doc.get("tunnel_geometry")
    if geometry is None and "tunnels" not in doc:
        return (), ()
    if not isinstance(geometry, dict):
        raise TypeError("Export the tunnel map from the Builder before baking")
    cuts, liners = geometry["cuts"], geometry["liners"]
    if len(cuts) > 2450 or len(liners) > 72:
        raise ValueError("Too many tunnel segments")
    parsed, surfaces = [], []
    for cut in cuts:
        bounds = numbers(cut["bounds"], 6, 2055)
        planes = [numbers(plane, 4, 4000) for plane in cut["planes"]]
        if not 4 <= len(planes) <= 24 or any(a > b for a, b in zip(bounds, bounds[3:])):
            raise ValueError("Invalid tunnel cutter")
        if any(not 0.995 <= math.hypot(*p[:3]) <= 1.005 for p in planes):
            raise ValueError("Invalid tunnel plane")
        parsed.append((bounds, planes))
    for liner in liners:
        verts = liner["vertices"]
        if len(verts) > 200000 or len(verts) % 3:
            raise ValueError("Invalid tunnel liner")
        surfaces.append(
            (
                liner["texture"],
                b"".join(VERTEX.pack(*numbers(v, 8, 100000)) for v in verts),
            )
        )
    return parsed, surfaces


def subtract(vertices, planes):
    cut = []
    current = vertices
    for x, y, z, limit in planes:
        ds = [x * p[0] + y * p[1] + z * p[2] - limit for p in current]
        if all(d > 0 for d in ds):
            return [vertices]
        if all(d <= 0 for d in ds):
            continue
        inside, outside = [], []
        a, da = current[-1], ds[-1]
        for b, db in zip(current, ds):
            if (da <= 0) != (db <= 0):
                t = da / (da - db)
                p = tuple(x + (y - x) * t for x, y in zip(a, b))
                n = math.hypot(*p[5:])
                if n > 1e-5:
                    p = (*p[:5], *(v / n for v in p[5:]))
                inside.append(p)
                outside.append(p)
            (inside if db <= 0 else outside).append(b)
            a, da = b, db
        if len(inside) < 3:
            return [vertices]
        if len(outside) >= 3:
            cut.append(outside)
        current = inside
    return cut


def carve(batch, cuts):
    if not cuts or not batch:
        return batch
    result = bytearray()
    for start in range(0, len(batch), 96):
        triangle = [
            VERTEX.unpack_from(batch, at) for at in (start, start + 32, start + 64)
        ]
        low = [min(v[k] for v in triangle) for k in range(3)]
        high = [max(v[k] for v in triangle) for k in range(3)]
        parts = [triangle]
        for box, planes in cuts:
            if any(a > b + 0.002 for a, b in zip(low, box[3:])) or any(
                a < b - 0.002 for a, b in zip(high, box)
            ):
                continue
            parts = [p for section in parts for p in subtract(section, planes)]
            if not parts:
                break
        if parts == [triangle]:
            result.extend(batch[start : start + 96])
            continue
        for p in parts:
            for i in range(1, len(p) - 1):
                u = tuple(p[i][k] - p[0][k] for k in range(3))
                v = tuple(p[i + 1][k] - p[0][k] for k in range(3))
                if (
                    math.hypot(
                        *(u[k - 2] * v[k - 1] - u[k - 1] * v[k - 2] for k in range(3))
                    )
                    > 0.000002
                ):
                    for vertex in (p[0], p[i], p[i + 1]):
                        result.extend(VERTEX.pack(*vertex))
    return result


def sync_walk_batch(street, walk):
    output = bytearray()
    for off in range(0, len(street), 96):
        if VERTEX.unpack_from(street, off)[3] != -2:
            output.extend(street[off : off + 96])
    for batch in walk:
        for x, y, z, _, v, nx, ny, nz in VERTEX.iter_unpack(batch):
            output.extend(VERTEX.pack(x, y, z, -2, v, nx, ny, nz))
    return output
