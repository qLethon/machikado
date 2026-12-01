# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Generate the original, seamless terrain block texture library."""

import json
import struct
import zlib
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path(__file__).resolve().parents[3] / "Content/District/Props/TerrainMaterials"
SIZE = 512
PALETTE = [
    ("地面", [
        ("ground-loam", "黒土", (93, 69, 50), "grit"), ("ground-sand", "砂", (193, 168, 119), "grit"),
        ("ground-clay", "赤土", (159, 99, 71), "grit"), ("ground-grass", "芝生", (85, 118, 55), "leaf"),
        ("ground-moss", "苔", (69, 89, 51), "leaf"), ("ground-gravel", "砂利", (131, 125, 111), "leaf"),
    ]),
    ("石・舗装", [
        ("stone-concrete", "コンクリート", (144, 143, 136), "slab"),
        ("stone-asphalt", "アスファルト", (67, 69, 72), "grit"),
        ("stone-slate", "スレート", (91, 103, 110), "slab"),
        ("stone-limestone", "石灰岩", (184, 166, 133), "grit"),
        ("stone-pavers", "敷石", (145, 132, 116), "brick"),
        ("stone-terrazzo", "テラゾー", (184, 171, 158), "leaf"),
    ]),
    ("木材", [
        ("wood-pine", "パイン材", (180, 141, 91), "wood"), ("wood-oak", "オーク材", (151, 112, 74), "wood"),
        ("wood-walnut", "ウォルナット", (99, 68, 49), "wood"), ("wood-grey", "灰色の木板", (137, 131, 119), "wood"),
        ("wood-white", "白塗りの板", (196, 191, 176), "wood"), ("wood-plywood", "合板", (188, 153, 102), "grain"),
    ]),
    ("壁・タイル", [
        ("wall-brick-red", "赤レンガ", (162, 87, 64), "brick"), ("wall-brick-light", "白レンガ", (196, 187, 165), "brick"),
        ("wall-plaster", "白い漆喰", (200, 194, 179), "grit"), ("wall-tile-white", "白タイル", (207, 210, 201), "tile"),
        ("wall-tile-blue", "青タイル", (77, 128, 154), "tile"), ("wall-cinder", "コンクリートブロック", (121, 124, 124), "brick"),
    ]),
    ("金属", [
        ("metal-steel", "鋼板", (121, 135, 144), "grain"), ("metal-aluminum", "アルミ", (170, 175, 180), "grain"),
        ("metal-rust", "錆びた鉄", (124, 86, 65), "leaf"), ("metal-diamond", "縞鋼板", (103, 118, 129), "diamond"),
        ("metal-corrugated", "波板", (122, 147, 154), "wave"), ("metal-painted", "塗装鋼板", (82, 102, 92), "slab"),
    ]),
    ("樹脂・ゴム", [
        ("plastic-white", "白い樹脂", (205, 204, 192), "plain"), ("plastic-blue", "青い樹脂", (65, 133, 179), "plain"),
        ("plastic-red", "赤い樹脂", (175, 74, 68), "plain"), ("plastic-yellow", "黄色い樹脂", (211, 165, 65), "plain"),
        ("plastic-rubber", "黒いゴム", (66, 65, 65), "diamond"), ("plastic-mat", "緑のマット", (80, 129, 105), "tile"),
    ]),
]


def noise(rng, nx, ny):
    grid = rng.random((ny, nx)) - .5
    f = np.arange(SIZE) / SIZE
    a, b = f * nx, f * ny
    ix, iy = a.astype(int), b.astype(int)
    fx, fy = a % 1, b % 1
    along = grid[:, ix]*(1-fx) + grid[:, (ix+1) % nx]*fx
    return along[iy]*(1-fy[:, None]) + along[(iy+1) % ny]*fy[:, None]


def texture(rgb, design, seed):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[:SIZE, :SIZE] / SIZE
    grain = noise(rng, 64, 64)
    shade = 4*(rng.random(x.shape)-.5) + 7*grain + 10*noise(rng, 8, 8)
    if design in ("grit", "leaf"):
        shade += 21*grain + (13 if design == "grit" else 30)*noise(rng, 32, 32)
    if design in ("wood", "grain"):
        shade += 33*noise(rng, 2, 84) + 10*np.cos(2*np.pi*(y*39 + noise(rng, 4, 11)))
        if design == "wood":
            shade -= np.where(y*4 % 1 < .018, 43, 0)
    if design in ("brick", "tile", "slab"):
        rows, cols = {"brick": (6, 3), "tile": (5, 5), "slab": (2, 2)}[design]
        row = (y*rows).astype(int)
        xx = x*cols + (row % 2)*.5*(design == "brick")
        yy = y*rows
        shadow = (xx % 1 < .045) | (yy % 1 < .045)
        light = (xx % 1 > .98) | (yy % 1 > .98)
        shade += rng.uniform(-11, 11, (rows, cols))[row, xx.astype(int) % cols]
        shade += np.where(shadow, -38, np.where(light, 14, 0))
    if design == "wave":
        shade += 24*np.cos(x*2*np.pi*12)
    if design == "diamond":
        diag = 1 - abs((x*16+y*16) % 1 * 2 - 1)
        bands = 1 - abs((x*16-y*16) % 1 * 2 - 1)
        shade += np.where((diag > .76) & (bands > .30), 28*(bands-.3), 0)
    if design == "plain":
        shade *= .23
    return Image.fromarray(np.clip(np.asarray(rgb)[None, None, :] + shade[..., None], 0, 255).astype(np.uint8))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    keys = []
    manifest = []
    for name, entries in PALETTE:
        manifest.append({"name": name, "textures": [{"id": key, "name": label} for key, label, _, _ in entries]})
        for key, _, rgb, design in entries:
            keys.append(key)
            texture(rgb, design, len(keys)+4388).save(OUT / f"{key}.jpg", quality=95, subsampling=0)
    (OUT / "materials.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    # Each face is authored as a quad with standard UVs. The base is z=0.
    a, b, c, d = (-.5, -.5, 0), (.5, -.5, 0), (.5, .5, 0), (-.5, .5, 0)
    e, f, g, h = (-.5, -.5, 1), (.5, -.5, 1), (.5, .5, 1), (-.5, .5, 1)
    faces = [
        ((e, f, g, h), (0, 0, 1)), ((d, c, b, a), (0, 0, -1)),
        ((a, b, f, e), (0, -1, 0)), ((c, d, h, g), (0, 1, 0)),
        ((b, c, g, f), (1, 0, 0)), ((d, a, e, h), (-1, 0, 0)),
    ]
    uv = ((0, 1), (1, 1), (1, 0), (0, 0))
    mesh = b"".join(struct.pack("<8f", *face[i], *uv[i], *normal)
                    for face, normal in faces for i in (0, 1, 2, 0, 2, 3))
    raw = struct.pack("<4sI10I", b"MW04", 10, *([0]*9), 36) + mesh
    (OUT / "block.mesh").write_bytes(struct.pack("<4sI", b"MWZ4", len(raw)) + zlib.compress(raw, 9))


if __name__ == "__main__":
    main()
