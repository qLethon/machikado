# /// script
# dependencies = ["numpy", "pillow>=10.1"]
# ///
"""Make original fixed-size tabletop props and thumbnails for Mapwar Builder."""

import json
import math
import struct
import zlib
from itertools import pairwise
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parents[3] / "Content/District/Props"
TILE = 256
ATLAS = (TILE * 3, TILE * 2)
# Game metres in the toy-scale room; independently chosen proportions at each size.
BOXES = [
    (
        "cookie",
        "クッキーの箱",
        "BUTTER COOKIES",
        "#d7a353",
        "#713928",
        "cookie",
        [(1.25, 0.82, 0.46), (2.7, 1.75, 0.92), (4.6, 2.9, 1.45)],
    ),
    (
        "chocolate",
        "チョコの箱",
        "DARK CHOCOLATE",
        "#703d70",
        "#e6c77f",
        "chocolate",
        [(1.1, 0.7, 0.30), (2.25, 1.4, 0.54), (4.15, 2.5, 1.02)],
    ),
    (
        "candy",
        "キャンディの箱",
        "FRUIT CANDY",
        "#d86d70",
        "#fbdd99",
        "candy",
        [(0.9, 0.9, 0.9), (1.65, 1.65, 1.65), (2.5, 2.5, 2.5)],
    ),
    (
        "cracker",
        "クラッカーの箱",
        "SODA CRACKERS",
        "#638d91",
        "#f5d366",
        "cookie",
        [(1.10, 0.60, 1.38), (1.9, 1.02, 2.45), (2.85, 1.45, 3.65)],
    ),
    (
        "tool",
        "工具箱",
        "WORKSHOP",
        "#434d59",
        "#eeba52",
        "tool",
        [(1.85, 0.92, 0.65), (3.65, 1.75, 1.24), (6.1, 2.9, 2.05)],
    ),
    (
        "parts",
        "部品ケース",
        "SMALL PARTS",
        "#3a6860",
        "#e8a769",
        "tool",
        [(1.15, 0.8, 0.28), (2.15, 1.5, 0.55), (3.95, 2.55, 1.0)],
    ),
    (
        "tissue",
        "ティッシュ箱",
        "SOFT TISSUE",
        "#93aaa0",
        "#f2e7d4",
        "tissue",
        [(1.2, 0.85, 0.52), (2.55, 1.35, 0.75), (3.6, 2.02, 1.2)],
    ),
    (
        "stationery",
        "文具の箱",
        "DESK SUPPLIES",
        "#566e9e",
        "#e6d6a4",
        "stripes",
        [(1.6, 0.56, 0.35), (2.85, 1.15, 0.59), (4.15, 1.8, 0.97)],
    ),
    (
        "parcel",
        "段ボール箱",
        "PARCEL",
        "#b18759",
        "#efcf9e",
        "parcel",
        [(1.23, 1.23, 1.23), (2.25, 2.25, 2.25), (3.55, 3.55, 3.55)],
    ),
    (
        "tea",
        "紅茶の箱",
        "GARDEN TEA",
        "#8b9661",
        "#f3dda4",
        "tea",
        [(1.08, 0.72, 0.68), (1.87, 1.14, 1.15), (3.0, 1.75, 1.85)],
    ),
]
BOXES += [
    (
        "plywood-panel",
        "合板の薄壁",
        "PLYWOOD",
        "#af875b",
        "#e6c291",
        "parcel",
        [(2.1, 0.14, 1.4), (4.2, 0.21, 2.7), (7.2, 0.32, 4.2)],
    ),
    (
        "plastic-panel",
        "樹脂の仕切り板",
        "DIVIDER",
        "#75929a",
        "#d8ebdf",
        "stripes",
        [(1.6, 0.12, 1.2), (3.4, 0.19, 2.3), (5.8, 0.28, 3.5)],
    ),
    (
        "steel-panel",
        "鋼板の間仕切り",
        "STEEL PANEL",
        "#4d606a",
        "#a9c6c4",
        "tool",
        [(1.8, 0.17, 1.8), (3.65, 0.25, 3.1), (6.3, 0.36, 4.6)],
    ),
    (
        "display-panel",
        "厚紙の展示パネル",
        "DISPLAY BOARD",
        "#e3cbb5",
        "#a15f4e",
        "stripes",
        [(1.5, 0.10, 1.3), (3.0, 0.16, 2.6), (5.2, 0.24, 4.0)],
    ),
]
CUPS = [
    (
        "coffee",
        "コーヒーカップ",
        "ROAST COFFEE",
        "#c69867",
        "#653d2e",
        "#302b2a",
        [(1.0, 1.1), (1.35, 1.65), (1.75, 2.35)],
    ),
    (
        "soda",
        "ソーダカップ",
        "CITRUS SODA",
        "#79aeb4",
        "#f4dc76",
        "#e5e9db",
        [(1.05, 1.18), (1.47, 1.9), (1.95, 2.65)],
    ),
    (
        "yogurt",
        "ヨーグルトカップ",
        "PLAIN YOGURT",
        "#e4d6df",
        "#7b5d83",
        "#eee2ea",
        [(1.05, 0.75), (1.5, 1.1), (2.14, 1.45)],
    ),
    (
        "ice",
        "アイスカップ",
        "VANILLA ICE",
        "#796e9b",
        "#f0ddbc",
        "#ccbbd0",
        [(1.19, 0.73), (1.69, 1.03), (2.37, 1.28)],
    ),
]
SIZE_NAMES = [("small", "小", "S"), ("medium", "中", "M"), ("large", "大", "L")]


def font(size):
    return ImageFont.load_default(size=size)


def panel(title, base, ink, style, face, code):
    im = Image.new("RGB", (TILE, TILE), base)
    d = ImageDraw.Draw(im)
    dark = tuple(int(c * 0.72) for c in im.getpixel((0, 0)))
    light = tuple(min(int(c * 1.14 + 6), 255) for c in im.getpixel((0, 0)))
    d.rectangle((4, 4, 251, 251), outline=dark, width=5)
    if style == "tool":
        d.rectangle((0, 30, 256, 70), fill=dark)
        for x in (35, 185):
            d.rounded_rectangle(
                (x, 48, x + 37, 101), radius=5, fill=ink, outline=dark, width=3
            )
            d.rectangle((x + 7, 63, x + 30, 72), fill=dark)
        for z in (190, 205, 220):
            d.line((16, z, 239, z), fill=dark, width=5)
    elif style == "parcel":
        d.rectangle((107, 0, 149, 256), fill=light)
        d.rectangle((15, 154, 142, 222), fill=ink)
        for i, w in enumerate((2, 3, 1, 4, 2, 5, 3, 1, 4, 5, 1, 3)):
            d.line((26 + i * 8, 166, 26 + i * 8, 196), fill=dark, width=w)
        d.line((128, 0, 128, 256), fill=dark, width=2)
    elif style == "tissue" and face == 4:
        d.rounded_rectangle(
            (32, 85, 224, 161), radius=38, fill=dark, outline=ink, width=6
        )
        d.polygon(
            (
                (44, 120),
                (87, 93),
                (115, 108),
                (154, 90),
                (215, 132),
                (133, 150),
                (56, 138),
            ),
            fill="#f6f0e7",
        )
        d.line((60, 134, 133, 121, 199, 132), fill="#b7beb8", width=3)
    else:
        d.rounded_rectangle((17, 18, 239, 237), radius=23, outline=ink, width=2)
        if style in ("cookie", "candy", "chocolate", "tea"):
            for x, y in ((70, 160), (125, 183), (180, 151)):
                if style == "chocolate":
                    d.rounded_rectangle(
                        (x - 24, y - 16, x + 24, y + 16),
                        radius=6,
                        fill="#854e38",
                        outline=ink,
                        width=2,
                    )
                    d.line((x, y - 12, x, y + 12), fill=ink, width=2)
                elif style == "tea":
                    d.ellipse((x - 23, y - 9, x + 23, y + 9), fill=ink)
                    d.line((x - 16, y, x + 16, y), fill=dark, width=2)
                else:
                    d.ellipse(
                        (x - 25, y - 22, x + 25, y + 22),
                        fill=ink,
                        outline=dark,
                        width=2,
                    )
                    if style == "cookie":
                        for dx, dy in ((8, -9), (-13, -4), (9, 8), (-7, 10), (0, -2)):
                            d.ellipse(
                                (x + dx - 2, y + dy - 2, x + dx + 2, y + dy + 2),
                                fill=dark,
                            )
                    else:
                        d.polygon(
                            ((x - 17, y - 17), (x - 41, y), (x - 17, y + 17)), fill=ink
                        )
        elif style in ("soda", "stripes", "yogurt", "ice", "coffee"):
            for i in range(4):
                d.arc(
                    (30 + i * 9, 126 + i * 7, 226 - i * 9, 244 - i * 5),
                    186,
                    350,
                    fill=ink,
                    width=3,
                )
            if style == "soda":
                for x, y, r in ((59, 145, 11), (189, 174, 16), (153, 145, 9)):
                    d.ellipse((x - r, y - r, x + r, y + r), outline=ink, width=3)
    if not (style == "tissue" and face == 4):
        d.rounded_rectangle((27, 100, 229, 137), radius=7, fill=dark)
        d.text((128, 118), title, anchor="mm", font=font(20), fill=ink)
    d.text(
        (129, 226), f"{code}  /  {face + 1:02}", anchor="mm", font=font(13), fill=ink
    )
    return im


def quad(out, points, normals, panel_index, uv=((0, 1), (1, 1), (1, 0), (0, 0))):
    ox, oy = panel_index % 3 * TILE, panel_index // 3 * TILE
    for i in (0, 1, 2, 0, 2, 3):
        u, v = uv[i]
        out.append(
            (
                *points[i],
                (ox + 4 + u * (TILE - 8)) / ATLAS[0],
                (oy + 4 + v * (TILE - 8)) / ATLAS[1],
                *normals[i],
            )
        )


def box(size):
    x, y, z = size[0] * 0.5, size[1] * 0.5, size[2]
    a, b, c, d = (-x, -y, 0), (x, -y, 0), (x, y, 0), (-x, y, 0)
    e, f, g, h = (-x, -y, z), (x, -y, z), (x, y, z), (-x, y, z)
    out = []
    for i, (points, normal) in enumerate(
        [
            ((a, b, f, e), (0, -1, 0)),
            ((b, c, g, f), (1, 0, 0)),
            ((c, d, h, g), (0, 1, 0)),
            ((d, a, e, h), (-1, 0, 0)),
            ((e, f, g, h), (0, 0, 1)),
            ((d, c, b, a), (0, 0, -1)),
        ]
    ):
        quad(out, points, [normal] * 4, i)
    return out


def cup(size, drink):
    r, z = size[0] * 0.5, size[2]
    n = 32
    rings = (
        (
            (0.69, 0),
            (0.72, 0.045),
            (0.92, 0.86),
            (0.99, 0.87),
            (1, 0.91),
            (1, 0.96),
            (0.93, 1),
        )
        if drink
        else ((0.73, 0), (0.79, 0.08), (0.95, 0.92), (1, 0.94), (1, 0.98), (0.96, 1))
    )
    out = []
    for i in range(n):
        angles = [2 * math.pi * j / n for j in (i, i + 1)]
        cs, sn = zip(*[(math.cos(a), math.sin(a)) for a in angles])

        def pt(j, ring, cs=cs, sn=sn):
            rad, height = ring
            return (r * rad * cs[j], r * rad * sn[j], z * height)

        for k, (bottom, top) in enumerate(pairwise(rings)):
            if k == 1:
                slope = (bottom[0] - top[0]) * r / ((top[1] - bottom[1]) * z)
                length = math.hypot(1, slope)
                a, b = [
                    (cs[j] / length, sn[j] / length, slope / length) for j in (0, 1)
                ]
                u, v = (i % 16) / 16, (i % 16 + 1) / 16
                uv = ((u, 1), (v, 1), (v, 0), (u, 0))
                tile = 0
            else:
                dr, dz = (top[0] - bottom[0]) * r, (top[1] - bottom[1]) * z
                length = math.hypot(dr, dz)
                a, b = [
                    (cs[j] * dz / length, sn[j] * dz / length, -dr / length)
                    for j in (0, 1)
                ]
                uv = ((0.1, 0.8), (0.9, 0.8), (0.9, 0.2), (0.1, 0.2))
                tile = 3 if k >= 2 else 2
            quad(
                out,
                (pt(0, bottom), pt(1, bottom), pt(1, top), pt(0, top)),
                (a, b, b, a),
                tile,
                uv,
            )
        for ring, tile, direction in ((rings[-1], 4, 1), (rings[0], 5, -1)):
            a, b = (0, 1) if direction > 0 else (1, 0)
            ua, uvb = (
                (0.5 + cs[a] * 0.47, 0.5 - sn[a] * 0.47),
                (0.5 + cs[b] * 0.47, 0.5 - sn[b] * 0.47),
            )
            quad(
                out,
                ((0, 0, ring[1] * z), pt(a, ring), pt(b, ring), (0, 0, ring[1] * z)),
                [(0, 0, direction)] * 4,
                tile,
                ((0.5, 0.5), ua, uvb, (0.5, 0.5)),
            )
            del out[-3:]  # discard the degenerate second triangle of the fan
    return out


def thumbnail(vertices, image):
    w, h = 204, 164
    data = np.array(vertices).reshape(-1, 3, 8)
    view = np.array([0.52, -0.72, 0.47])
    view /= np.linalg.norm(view)
    right = np.cross([0.0, 0.0, 1.0], view)
    right /= np.linalg.norm(right)
    up = np.cross(view, right)
    xyz = data[:, :, :3]
    xp, yp, depth = xyz @ right, xyz @ up, xyz @ view
    factor = min(170 / np.ptp(xp), 132 / np.ptp(yp))
    xp = (xp - (xp.max() + xp.min()) * 0.5) * factor + w * 0.5
    yp = h * 0.5 - (yp - (yp.max() + yp.min()) * 0.5) * factor
    diffuse = data[:, :, 5:] @ np.array([-0.25, -0.4, 0.8])
    pix = np.zeros((h, w, 4), np.uint8)
    zbuf = np.full((h, w), -np.inf)
    atlas = np.asarray(image)
    grid_y, grid_x = np.mgrid[:h, :w] + 0.5
    for x, y, z, uv, lit in zip(xp, yp, depth, data[:, :, 3:5], diffuse):
        denominator = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2])
        if abs(denominator) < 1e-7:
            continue
        sx = slice(max(0, int(min(x))), min(w, math.ceil(max(x))))
        sy = slice(max(0, int(min(y))), min(h, math.ceil(max(y))))
        gx, gy = grid_x[sy, sx] - x[2], grid_y[sy, sx] - y[2]
        a = ((y[1] - y[2]) * gx + (x[2] - x[1]) * gy) / denominator
        b = ((y[2] - y[0]) * gx + (x[0] - x[2]) * gy) / denominator
        c = 1 - a - b
        new_z = a * z[0] + b * z[1] + c * z[2]
        zb, rgba = zbuf[sy, sx], pix[sy, sx]
        visible = (a >= 0) & (b >= 0) & (c >= 0) & (new_z > zb)
        if np.any(visible):
            a, b, c = a[visible], b[visible], c[visible]
            u, v = (a[:, None] * uv[0] + b[:, None] * uv[1] + c[:, None] * uv[2]).T
            shade = np.clip(0.78 + 0.25 * (a * lit[0] + b * lit[1] + c * lit[2]), 0, 1)
            rgba[visible, :3] = (
                atlas[(v * ATLAS[1]).astype(int), (u * ATLAS[0]).astype(int)]
                * shade[:, None]
            )
            rgba[visible, 3] = 255
            zb[visible] = new_z[visible]
    return Image.fromarray(pix).resize((153, 123), Image.Resampling.LANCZOS)


def write_kit(out):
    props = {}
    for shape, families in (("box", BOXES), ("cup", CUPS)):
        for key, name, title, base, ink, style, sizes in families:
            for (tag, jp, code), dimensions in zip(SIZE_NAMES, sizes):
                asset = f"desk-kit-{key}-{tag}"
                folder = out / asset
                (folder / "Facades").mkdir(parents=True, exist_ok=True)
                if shape == "box":
                    size = dimensions
                    vertices = box(size)
                    panels = [panel(title, base, ink, style, i, code) for i in range(6)]
                else:
                    size = dimensions[0], dimensions[0], dimensions[1]
                    drink = key in ("coffee", "soda")
                    vertices = cup(size, drink)
                    panels = [panel(title, base, ink, key, i, code) for i in range(6)]
                    panels[3] = Image.new("RGB", (TILE, TILE), style)
                    lid = panels[4] = Image.new("RGB", (TILE, TILE), style)
                    draw = ImageDraw.Draw(lid)
                    for ra in (101, 113):
                        draw.ellipse(
                            (128 - ra, 128 - ra, 128 + ra, 128 + ra),
                            outline=ink,
                            width=2,
                        )
                    if drink:
                        draw.rounded_rectangle(
                            (69, 167, 187, 209),
                            radius=21,
                            fill=style,
                            outline=ink,
                            width=3,
                        )
                        draw.rounded_rectangle(
                            (91, 175, 165, 190), radius=7, fill="#211f23"
                        )
                    else:
                        draw.text(
                            (128, 128), title, anchor="mm", font=font(21), fill=ink
                        )
                image = Image.new("RGB", ATLAS)
                for i, tile in enumerate(panels):
                    image.paste(tile, (i % 3 * TILE, i // 3 * TILE))
                image.save(folder / "Facades/Kannai_0.jpg", quality=92, subsampling=0)
                thumbnail(vertices, image).save(folder / "icon.png")
                raw = struct.pack("<4sI10I", b"MW04", 10, *([0] * 9), len(vertices))
                raw += b"".join(struct.pack("<8f", *v) for v in vertices)
                (folder / "prop.mesh").write_bytes(
                    struct.pack("<4sI", b"MWZ4", len(raw)) + zlib.compress(raw, 9)
                )
                props[asset] = {
                    "name": f"{name}・{jp}",
                    "role": "container",
                    "size_m": size,
                    "shape": shape,
                }
    (out / "desk-kit.json").write_text(
        json.dumps({"version": 1, "props": props}, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )


if __name__ == "__main__":
    write_kit(OUT)
