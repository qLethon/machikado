"""Overhead minimap of a baked builder map, drawn from its final meshes (stage, props, tunnels).

Standard library only, like bake_district.py. The chart covers a square around the
stage's build surface; the game reads the same square from district.json "chart".
"""

import math
import struct
import zlib

BACKGROUND = (0x2B, 0x31, 0x38)
BELOW = (0x23, 0x29, 0x2F)
FLOOR = (0xE8, 0xE2, 0xD2)
LOW = (0xB8, 0xC7, 0xC6)
HIGH = (0x4F, 0x6B, 0x73)
EDGE = (0x1F, 0x26, 0x2C)
WATER = (139, 182, 191)  # The game reads this colour as water; never emit it.


def chart_square(surfaces, margin=3.0):
    """Centre and half extent of the square chart around the build surface polygons."""
    xs = [p[0] for s in surfaces for p in s["polygon"]]
    ys = [p[1] for s in surfaces for p in s["polygon"]]
    cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    half = max(max(xs) - min(xs), max(ys) - min(ys)) / 2 + margin
    return [round(cx, 3), round(cy, 3)], round(half, 3)


def heightmap(batches, vertex, center, half, size, ceiling):
    """Highest upward-facing surface per pixel; None where nothing is below the ceiling."""
    cx, cy = center
    scale = size / (2 * half)
    top = [None] * (size * size)
    for batch in batches:
        verts = list(vertex.iter_unpack(batch))
        for i in range(0, len(verts) - 2, 3):
            tri = verts[i : i + 3]
            if (tri[0][7] + tri[1][7] + tri[2][7]) < 0.75 or min(v[2] for v in tri) > ceiling:
                continue
            pts = [((v[0] - cx + half) * scale, (half - (v[1] - cy)) * scale, v[2]) for v in tri]
            (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = pts
            det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
            if abs(det) < 1e-9:
                continue
            # z as a plane over pixel coordinates.
            a = ((z1 - z0) * (y2 - y0) - (z2 - z0) * (y1 - y0)) / det
            b = ((x1 - x0) * (z2 - z0) - (x2 - x0) * (z1 - z0)) / det
            row0 = max(0, math.ceil(min(y0, y1, y2) - 0.5))
            row1 = min(size - 1, math.floor(max(y0, y1, y2) - 0.5))
            edges = ((x0, y0, x1, y1), (x1, y1, x2, y2), (x2, y2, x0, y0))
            for row in range(row0, row1 + 1):
                py = row + 0.5
                crossings = []
                for ax, ay, bx, by in edges:
                    if (ay <= py < by) or (by <= py < ay):
                        crossings.append(ax + (py - ay) * (bx - ax) / (by - ay))
                if len(crossings) < 2:
                    continue
                left, right = min(crossings), max(crossings)
                col0 = max(0, math.ceil(left - 0.5))
                col1 = min(size - 1, math.floor(right - 0.5))
                base = row * size
                for col in range(col0, col1 + 1):
                    z = z0 + a * (col + 0.5 - x0) + b * (py - y0)
                    if z > ceiling:
                        continue
                    old = top[base + col]
                    if old is None or z > old:
                        top[base + col] = z
    return top


def colour(z, floor_z):
    if z is None:
        return BACKGROUND
    if z < floor_z - 0.5:
        return BELOW
    if z <= floor_z + 0.15:
        return FLOOR
    t = min(1.0, (z - floor_z) / 12.0)
    c = tuple(round(l + (h - l) * t) for l, h in zip(LOW, HIGH))
    return c if c != WATER else (c[0] + 1, c[1], c[2])


def chart_pixels(top, size, floor_z):
    """RGB rows. Steps taller than a stair riser get a dark outline so walls read on the map."""
    rows = []
    for row in range(size):
        line = bytearray()
        for col in range(size):
            z = top[row * size + col]
            c = colour(z, floor_z)
            if z is not None and z >= floor_z - 0.5:
                for nr, nc in ((row - 1, col), (row + 1, col), (row, col - 1), (row, col + 1)):
                    if 0 <= nr < size and 0 <= nc < size:
                        n = top[nr * size + nc]
                        if n is None or n < z - 0.35:
                            c = EDGE
                            break
            line += bytes(c)
        rows.append(bytes(line))
    return rows


def write_png(path, width, height, rows):
    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + r for r in rows)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 6))
        + chunk(b"IEND", b"")
    )


def read_png(path):
    """Decode an 8-bit, non-interlaced RGB or RGBA PNG into RGB rows."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"Not a PNG: {path}")
    at, idat, header = 8, bytearray(), None
    while at < len(data):
        (length,) = struct.unpack_from(">I", data, at)
        kind = data[at + 4 : at + 8]
        body = data[at + 8 : at + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    width, height, depth, ctype, _, _, interlace = header
    if depth != 8 or ctype not in (2, 6) or interlace:
        raise ValueError(f"Unsupported PNG layout: {path}")
    bpp = 3 if ctype == 2 else 4
    raw = zlib.decompress(bytes(idat))
    stride = width * bpp
    rows, previous, at = [], bytearray(stride), 0
    for _ in range(height):
        kind, line = raw[at], bytearray(raw[at + 1 : at + 1 + stride])
        at += 1 + stride
        for i in range(stride):
            left = line[i - bpp] if i >= bpp else 0
            up = previous[i]
            corner = previous[i - bpp] if i >= bpp else 0
            if kind == 1:
                line[i] = (line[i] + left) & 255
            elif kind == 2:
                line[i] = (line[i] + up) & 255
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif kind == 4:
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                line[i] = (line[i] + (left if pa <= pb and pa <= pc else up if pb <= pc else corner)) & 255
        previous = line
        rows.append(bytes(line) if bpp == 3 else bytes(b for j, b in enumerate(line) if j % 4 != 3))
    return width, height, rows


def place_panel(selector_rows, chart_rows, chart_size, panel=(574, 72, 584)):
    """Replace the selector's map panel (the game's panelX/Y/Size) with the resampled chart."""
    x0, y0, side = panel
    out = [bytearray(r) for r in selector_rows]
    for r in range(side):
        src = chart_rows[min(chart_size - 1, r * chart_size // side)]
        line = out[y0 + r]
        for c in range(side):
            s = min(chart_size - 1, c * chart_size // side) * 3
            line[(x0 + c) * 3 : (x0 + c) * 3 + 3] = src[s : s + 3]
    return [bytes(r) for r in out]
