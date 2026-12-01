# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Original tunnel kits: non-slip floors, two-tone walls, and ceilings with fixtures."""

import json

import numpy as np
from PIL import Image
from terrain_materials import OUT, SIZE, texture

THEMES = [
    (
        "concrete",
        "打ち放し",
        (109, 113, 112),
        (90, 95, 91),
        (172, 172, 161),
        (142, 148, 141),
        "slab",
        "slab",
    ),
    (
        "brick",
        "レンガ",
        (129, 112, 99),
        (84, 83, 80),
        (151, 101, 84),
        (128, 100, 86),
        "pavers",
        "brick",
    ),
    (
        "tile",
        "白タイル",
        (104, 115, 115),
        (56, 102, 112),
        (204, 209, 199),
        (158, 170, 165),
        "tile",
        "tile",
    ),
    (
        "metal",
        "工業用金属",
        (98, 105, 110),
        (108, 89, 48),
        (155, 174, 185),
        (126, 139, 151),
        "diamond",
        "wave",
    ),
    (
        "wood",
        "木張り",
        (134, 105, 77),
        (98, 70, 47),
        (167, 136, 100),
        (145, 118, 89),
        "wood",
        "wood",
    ),
    (
        "plastic",
        "樹脂パネル",
        (90, 111, 98),
        (51, 99, 91),
        (179, 194, 177),
        (158, 181, 171),
        "diamond",
        "slab",
    ),
]
SURFACES = (("floor", "床"), ("wall", "壁"), ("ceiling", "天井"))
y, x = np.mgrid[:SIZE, :SIZE] / SIZE


def area(cx, cy, w, h):
    return (abs(x - cx) < w) & (abs(y - cy) < h)


def image(floor, low, high, ceiling, floor_style, wall_style, surface, seed):
    if surface == "floor":
        a = np.asarray(
            texture(floor, "brick" if floor_style == "pavers" else floor_style, seed)
        ).astype(float)
        curb = ((abs(x - 0.07) < 0.018) | (abs(x - 0.93) < 0.018)) & (
            (y * 4 % 1) < 0.62
        )
        a[curb] = 0.55 * a[curb] + 0.45 * np.array((184, 175, 128))
    elif surface == "wall":
        upper = np.asarray(texture(high, wall_style, seed)).astype(float)
        lower = np.asarray(
            texture(low, "slab" if wall_style != "wood" else "wood", seed + 100)
        )
        a = np.where((x < 0.36)[..., None], lower, upper)
        a[abs(x - 0.358) < 0.016] *= 0.49
        a[abs(x - 0.377) < 0.006] = np.minimum(255, a[abs(x - 0.377) < 0.006] + 29)
        # Vertical service joints and bolt heads at the foot of each wall panel.
        a[(y * 4 % 1) < 0.014] *= 0.64
        for v in (0.125, 0.375, 0.625, 0.875):
            a[((x - 0.095) ** 2 + (y - v) ** 2) < 0.007**2] = (48, 53, 53)
    else:
        style = {"brick": "brick", "wood": "wood", "wave": "wave"}.get(
            wall_style, "slab"
        )
        a = np.asarray(texture(ceiling, style, seed)).astype(float)
        a[abs(x - 0.25) < 0.018] *= 0.66
        a[abs(x - 0.75) < 0.018] *= 0.66
        glow = 28 * np.exp(-(((x - 0.5) / 0.16) ** 2) - ((y - 0.5) / 0.41) ** 2)
        a += glow[..., None]
        a[area(0.5, 0.5, 0.097, 0.36)] = (52, 61, 65)
        a[area(0.5, 0.5, 0.081, 0.334)] = (139, 149, 145)
        a[area(0.5, 0.5, 0.071, 0.313)] = (225, 229, 204)
        a[area(0.5, 0.5, 0.052, 0.305)] = (247, 246, 225)
        a[area(0.5, 0.18, 0.051, 0.007) | area(0.5, 0.82, 0.051, 0.007)] = (82, 91, 91)
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))


def main():
    groups = []
    OUT.mkdir(parents=True, exist_ok=True)
    for surface, label in SURFACES:
        entries = []
        for i, (key, name, *colors_and_styles) in enumerate(THEMES):
            tex = f"tunnel-{key}-{surface}"
            image(*colors_and_styles, surface, 7801 + i * 33 + len(groups)).save(
                OUT / f"{tex}.jpg", quality=95, subsampling=0
            )
            entries.append({"id": tex, "name": name})
        groups.append({"name": label, "textures": entries})
    (OUT / "tunnel-materials.json").write_text(
        json.dumps(groups, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )


if __name__ == "__main__":
    main()
