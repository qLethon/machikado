# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Build every map-builder stage preset at Toy Wars scale.

    uv run Tools/Art/Stages/stages.py            # all stages
    uv run Tools/Art/Stages/stages.py garden-day # one stage

Toy Wars' figures are about 3 cm tall (README.md), so a stage is real furniture
enlarged 50 times: one table is one arena, as in Toy Wars' Checkmate, where the
player designs their own starting positions and jump pads. Furniture keeps catalogue sizes. "fall" stages make the floor (or water) a hazard that
eliminates on touch; "wall" stages are enclosed. Model-town and factory stages
are dioramas: there the figure walks inside the model, at the model's scale.
"""
import sys

import numpy as np
from PIL import Image
from stage import (
    TOY_SCALE,
    Stage,
    checker_sheet,
    circle_poly,
    flat_sheet,
    graded,
    hedge_sheet,
    pegboard_sheet,
    photo_sheet,
    rect_poly,
    regular_poly,
    road_sheet,
    stripe_sheet,
    water_sheet,
)

R = TOY_SCALE  # real metres -> game metres
PINE, FLOOR_WOOD, PLASTER = (226, 188, 138), (206, 150, 96), (238, 230, 226)


def window_view(night=False):
    """The view out of a window: Codex's painting of a sunny (or moonlit) back garden, Concepts/window-view-*.png.

    Kept at its painted resolution, only enlarged with Lanczos to 3072 px so the
    sheet's mip chain has headroom; no crop, no reprojection. A figure on a table
    looks up through the window, so the sky is continued above the painting.
    The continuation starts from the painting's own sky colour, sampled column by
    column from sky pixels only (clouds and overhanging leaves are skipped) and
    smoothed, then deepens towards the zenith; the painting's top rows are
    blended into it so there is no seam."""
    image = Image.open(Stage.vendor("..", f"Concepts/window-view-{'night' if night else 'day'}.png")).convert("RGB")
    painted = np.asarray(image.resize((3072, 3072 * image.height // image.width), Image.Resampling.LANCZOS), np.float32)
    h = painted.shape[0]
    band = painted[: h // 6]
    r, g, b = band[..., 0], band[..., 1], band[..., 2]
    is_sky = (b > r + (12 if night else 30)) & (b >= g) & (band.sum(-1) < 3 * 235)   # blue, not cloud-white
    counts = is_sky.sum(0)
    column = np.where(counts[:, None] > 0, (band * is_sky[..., None]).sum(0) / np.maximum(counts, 1)[:, None], np.nan)
    overall = np.nanmedian(column, axis=0)
    column = np.where(np.isnan(column), overall, column)
    kernel = np.exp(-np.linspace(-3, 3, 601) ** 2)
    kernel /= kernel.sum()
    padded = np.pad(column, ((300, 300), (0, 0)), mode="edge")
    column = np.stack([np.convolve(padded[:, c], kernel, mode="valid") for c in range(3)], axis=1)
    extra = h // 2
    zenith = overall * (.60 if night else .80)
    t = np.linspace(1, 0, extra)[:, None, None] ** 1.4       # 1 at the top of the extension, 0 where the painting starts
    sky = column[None] * (1 - t) + zenith * t
    blend = h * 8 // 100
    ramp = (np.linspace(0, 1, blend) ** 1.5)[:, None, None]
    painted[:blend] = painted[:blend] * ramp + column[None] * (1 - ramp)
    return Image.fromarray(np.clip(np.concatenate([sky, painted]), 0, 255).astype(np.uint8))


def lit_room(s, width, depth, height=2.4, wall_rgb=PLASTER, floor="laminate_floor_02", floor_rgb=FLOOR_WOOD,
             window=(-.45, .45, .9, 1.9), night=False, curtains=True):
    """A real room (m) with a window in the north wall (x0, x1, z0, z1 in m); returns the half sizes in game m."""
    s.material("floor", graded(photo_sheet(floor), floor_rgb, .9), .5 * R)
    s.material("wall", graded(photo_sheet("white_plaster_02"), wall_rgb, .25), .5 * R)
    s.material("ceiling", graded(photo_sheet("ceiling_interior"), (244, 242, 238), .3), 1.0 * R)
    s.material("view", window_view(night), 1)
    wood(s)
    hx, hy = width * R / 2, depth * R / 2
    win = tuple(v * R for v in window)
    s.room(hx, hy, height * R, "wall", "floor", "ceiling", window=win, view="view", view_distance=1.0 * R)
    s.window_frame("frame", hy, win, depth=3.0)
    if curtains:
        s.material("curtain", flat_sheet((150, 168, 98)), 10)
        for x in (win[0] - .3 * R, win[1] + .05 * R):
            s.box("curtain", (x, hy - .08 * R, win[2] - .2 * R), (x + .25 * R, hy - .02 * R, min(height - .05, window[3] + .15) * R),
                  faces="sewt")
    return hx, hy


def wood(s, key="frame", rgb=(214, 172, 120)):
    if key not in s.materials:
        s.material(key, graded(photo_sheet("plywood"), rgb, .8), .5 * R)


def table(s, top, cx, cy, width, depth, height, legs="frame", round_=False, shelf=False):
    """A real table centred at (cx, cy) game m; sizes in real m. Its top joins the build surface; returns (poly, z)."""
    z, t = height * R, .03 * R
    hw, hd = width * R / 2, depth * R / 2
    poly = circle_poly(cx, cy, hw, 48) if round_ else rect_poly(cx - hw, cy - hd, cx + hw, cy + hd)
    s.slab(legs, poly, z - t, z)
    leg = .05 * R
    if round_:
        s.prism(legs, cx, cy, .02 * R, z - t, .04 * R, sides=12, top=False)
        s.prism(legs, cx, cy, 0, .02 * R, .25 * width * R, sides=16)
    else:
        for sx in (-1, 1):
            for sy in (-1, 1):
                x, y = cx + sx * (hw - leg), cy + sy * (hd - leg)
                s.box(legs, (x - leg / 2, y - leg / 2, 0), (x + leg / 2, y + leg / 2, z - t), faces="nsew")
        apron = .07 * R
        for (x0, y0, x1, y1) in [(cx - hw + leg, cy - hd + leg, cx + hw - leg, cy - hd + leg * 1.4),
                                 (cx - hw + leg, cy + hd - leg * 1.4, cx + hw - leg, cy + hd - leg),
                                 (cx - hw + leg, cy - hd + leg, cx - hw + leg * 1.4, cy + hd - leg),
                                 (cx + hw - leg * 1.4, cy - hd + leg, cx + hw - leg, cy + hd - leg)]:
            s.box(legs, (x0, y0, z - t - apron), (x1, y1, z - t), faces="nsewb")
        if shelf:
            s.box(legs, (cx - hw + leg, cy - hd + leg, .15 * R), (cx + hw - leg, cy + hd - leg, .17 * R))
    return poly, z


def floor_hazard(s, hx, hy, covering_z=0.0):
    s.hazard((-hx, -hy, -20.0), (hx, hy, max(.5, covering_z + .05)))


def rug_sheet(size=2048, band=(.10, .145), field=(96, 128, 162), stripe=(236, 222, 186)):
    weave = np.asarray(photo_sheet("fabric_pattern_07").convert("L").resize((512, 512)), dtype=np.float32) / 255
    weave = .88 + .24 * (np.tile(weave, (size // 512, size // 512)) - weave.mean())
    y, x = np.mgrid[0:size, 0:size] / size
    edge = np.minimum(np.minimum(x, 1 - x), np.minimum(y, 1 - y))
    cream = (edge > band[0]) & (edge < band[1])
    colour = np.where(cream[..., None], stripe, field).astype(np.float32)
    return Image.fromarray(np.clip(colour * weave[..., None], 0, 255).astype(np.uint8))


def concentric_sheet(size=2048, colours=((246, 196, 206), (250, 238, 214)), bands=6):
    y, x = np.mgrid[0:size, 0:size] / size - .5
    band = (np.hypot(x, y) * 2 * bands).astype(int) % len(colours)
    rgb = np.asarray(colours, np.float32)[band]
    weave = np.asarray(photo_sheet("fabric_pattern_07").convert("L").resize((512, 512)), np.float32) / 255
    rgb *= (.9 + .2 * (np.tile(weave, (size // 512, size // 512)) - weave.mean()))[..., None]
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))


def flat_rug(s, key, edge_key, x0, y0, x1, y1, z):
    s.quad(key, [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], uv=[(0, 1), (1, 1), (1, 0), (0, 0)])
    s.box(edge_key, (x0, y0, 0), (x1, y1, z), faces="nsew")


# Tables ------------------------------------------------------------------

def workbench(night=False):
    """One 1.8 x 0.9 m worktable (90 x 45 m, 45 m up)."""
    s = Stage("workbench-night" if night else "workbench-day", "夜の工作机" if night else "昼の工作机")
    s.boundary = "fall"
    wood(s)
    s.material("top", graded(photo_sheet("wood_table_001"), PINE, .9), .75 * R)
    hx, hy = lit_room(s, 3.4, 2.6, night=night)
    poly, z = table(s, "top", 0, 0, 1.8, .9, .9, shelf=True)
    s.build_surface_poly("top", [poly], z)
    s.material("rug", rug_sheet(), 1)
    s.material("rug_edge", flat_sheet((88, 118, 150)), 10)
    rug_top = .6
    flat_rug(s, "rug", "rug_edge", -1.3 * R, -.8 * R, 1.3 * R, .8 * R, rug_top)
    if night:
        s.prop("desk_lamp_arm_01", -1.2 * R, .9 * R, 0, yaw_deg=200)
    floor_hazard(s, hx, hy, rug_top)
    s.write({"lighting": "indoor_night" if night else "indoor_day", "concept": f"Tools/Art/Stages/Concepts/{s.id}.png"})


def round_table():
    """A 1.0 m round table (50 m across, 36 m up)."""
    s = Stage("round-table", "丸テーブル")
    s.boundary = "fall"
    wood(s, rgb=(170, 118, 74))
    s.material("top", graded(photo_sheet("wood_table_001"), (196, 140, 92), .9), .75 * R)
    hx, hy = lit_room(s, 2.8, 2.6, window=(-.4, .4, .9, 1.9))
    poly, z = table(s, "top", 0, 0, 1.0, 1.0, .72, round_=True)
    s.build_surface_poly("top", [poly], z)
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/round-table.png"})


def dining():
    """A 1.6 x 0.8 m dining table (80 x 40 m, 36 m up)."""
    s = Stage("dining-table", "ダイニングテーブル")
    s.boundary = "fall"
    wood(s, rgb=(150, 100, 62))
    s.material("top", graded(photo_sheet("wood_table_001"), (176, 120, 78), .9), .75 * R)
    hx, hy = lit_room(s, 3.2, 2.6, window=(-.4, .4, .9, 1.9))
    poly, z = table(s, "top", 0, 0, 1.6, .8, .72)
    s.build_surface_poly("top", [poly], z)
    s.material("lamp", flat_sheet((246, 236, 206)), 10)
    s.material("cord", flat_sheet((60, 60, 64)), 10)
    s.prism("cord", 0, 0, 1.7 * R, 2.4 * R, .3, sides=6, top=False)
    s.prism("lamp", 0, 0, 1.55 * R, 1.7 * R, .2 * R, sides=16, r_top=.04 * R)
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/dining-table.png"})


def twin_desks():
    """Two 1.0 x 0.6 m desks pushed face to face (50 x 60 m, 36 m up), with a centred desk screen."""
    s = Stage("twin-desks", "向かい合わせの事務机")
    s.boundary = "fall"
    s.material("frame", flat_sheet((112, 118, 126)), 10)
    s.material("top", graded(photo_sheet("wood_table_001"), (232, 226, 214), .6), .75 * R)
    s.material("screen", graded(photo_sheet("fabric_pattern_07"), (120, 146, 170), .5), .2 * R)
    hx, hy = lit_room(s, 2.4, 2.4, wall_rgb=(232, 234, 232))
    a = table(s, "top", 0, -.3 * R, 1.0, .6, .72)
    b = table(s, "top", 0, .3 * R, 1.0, .6, .72)
    s.build_surface_poly("top", [a[0], b[0]], [a[1], b[1]])
    s.box("screen", (-.25 * R, -.4, a[1]), (.25 * R, .4, a[1] + .3 * R))
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/twin-desks.png"})


def kitchen_counter():
    """A 2.4 m counter, 0.6 m deep (120 x 30 m, 45 m up), against the wall."""
    s = Stage("kitchen-counter", "キッチンカウンター")
    s.boundary = "fall"
    hx, hy = lit_room(s, 3.0, 1.8, window=(-.4, .4, 1.1, 1.9), curtains=False)
    s.material("floor", checker_sheet((226, 222, 210), (124, 140, 160), cells=2), .6 * R)
    s.material("counter", graded(photo_sheet("marble_01"), (236, 234, 228), .5), .5 * R)
    s.material("cabinet", flat_sheet((176, 208, 178)), 10)
    s.material("tiles", graded(photo_sheet("square_tiled_wall"), (242, 242, 238), .7), .5 * R)
    s.material("steel", flat_sheet((196, 200, 206)), 10)
    s.material("water", water_sheet(), .3 * R)
    wood(s)
    y0, z = hy - .6 * R, .9 * R
    counter = rect_poly(-1.2 * R, y0, 1.2 * R, hy)
    s.slab("cabinet", counter, 0, z - .03 * R, bottom=False)
    s.slab("counter", counter, z - .03 * R, z, bottom=False)
    s.build_surface_poly("counter", [counter], z)
    # A sink: a steel rim with water inside, which eliminates like the floor.
    sx0, sx1, sy0, sy1 = -.25 * R, .25 * R, y0 + .1 * R, hy - .1 * R
    s.box("steel", (sx0, sy0, z), (sx1, sy1, z + .2), faces="t")
    s.quad("water", [(sx0 + 1, sy0 + 1, z + .25), (sx1 - 1, sy0 + 1, z + .25), (sx1 - 1, sy1 - 1, z + .25), (sx0 + 1, sy1 - 1, z + .25)])
    s.hazard((sx0 + 1, sy0 + 1, z - 10), (sx1 - 1, sy1 - 1, z + .3))
    s.quad("tiles", [(-hx, hy - .05, z), (hx, hy - .05, z), (hx, hy - .05, z + .6 * R), (-hx, hy - .05, z + .6 * R)])
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/kitchen-counter.png"})


def l_counter():
    """A U-shaped counter: the original L and its mirrored wing."""
    s = Stage("l-counter", "コの字キッチン")
    s.boundary = "fall"
    hx, hy = lit_room(s, 2.4, 1.8, window=(-.35, .35, 1.1, 1.9), curtains=False)
    s.material("floor", checker_sheet((230, 226, 214), (196, 96, 88), cells=2), .6 * R)
    s.material("counter", graded(photo_sheet("marble_01"), (240, 238, 232), .45), .5 * R)
    s.material("cabinet", flat_sheet((246, 222, 140)), 10)
    wood(s)
    d, z = .6 * R, .9 * R
    front = hy - 1.2 * R
    shape = [(-hx, front), (-hx + d, front), (-hx + d, hy - d), (hx - d, hy - d),
             (hx - d, front), (hx, front), (hx, hy), (-hx, hy)]
    s.slab("cabinet", shape, 0, z - .03 * R, bottom=False)
    s.slab("counter", shape, z - .03 * R, z, bottom=False)
    s.build_surface_poly("counter", [shape], z)
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/l-counter.png"})


def bathroom():
    """A centred washstand opposite a bath, with a continuous walkable rim."""
    s = Stage("bathroom", "洗面台とお風呂")
    s.boundary = "fall"
    hx, hy = lit_room(s, 2.4, 1.8, wall_rgb=(240, 240, 236), window=(-.3, .3, 1.4, 1.9), curtains=False)
    s.material("floor", checker_sheet((240, 240, 238), (40, 42, 46), cells=8, grout=(180, 180, 176), grout_px=3), .4 * R)
    s.material("counter", graded(photo_sheet("marble_01"), (246, 246, 244), .35), .5 * R)
    s.material("cabinet", graded(photo_sheet("plywood"), (220, 190, 150), .7), .25 * R)
    s.material("tub", flat_sheet((236, 242, 246)), 10)
    s.material("water", water_sheet(), .3 * R)
    s.material("view", flat_sheet((210, 226, 236)), 1)  # frosted glass
    vz = .85 * R
    vanity = rect_poly(-.5 * R, hy - .5 * R, .5 * R, hy)
    s.slab("cabinet", vanity, 0, vz - .03 * R, bottom=False)
    s.slab("counter", vanity, vz - .03 * R, vz, bottom=False)
    tz, rim = .55 * R, .08 * R
    tx0, tx1, ty0, ty1 = -.7 * R, .7 * R, -hy, -hy + .7 * R
    ix0, ix1, iy0, iy1 = tx0 + rim, tx1 - rim, ty0 + rim, ty1 - rim
    rims = [rect_poly(tx0, ty0, tx1, iy0), rect_poly(tx0, iy1, tx1, ty1),
            rect_poly(tx0, iy0, ix0, iy1), rect_poly(ix1, iy0, tx1, iy1)]
    for poly in rims:
        s.slab("tub", poly, 0, tz, bottom=False)
    s.polygon("water", rect_poly(ix0, iy0, ix1, iy1), .4 * R)
    s.hazard((ix0, iy0, -20), (ix1, iy1, .42 * R))
    s.build_surface_poly("counter", [vanity], vz)
    for poly in rims:
        s.walk_poly("tub", poly, tz)
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/bathroom.png"})


def garage():
    """A 1.8 x 0.6 m workbench (90 x 30 m, 45 m up) with a wall-mounted pegboard."""
    s = Stage("garage", "ガレージの作業台")
    s.boundary = "fall"
    s.material("floor", graded(photo_sheet("smooth_concrete_floor"), (150, 152, 152), .8), 1.0 * R)
    s.material("wall", graded(photo_sheet("white_plaster_02"), (214, 210, 200), .35), .5 * R)
    s.material("ceiling", graded(photo_sheet("ceiling_interior"), (220, 218, 214), .3), 1.0 * R)
    s.material("top", graded(photo_sheet("plywood"), (206, 166, 112), .9), .25 * R)
    wood(s, rgb=(170, 128, 84))
    s.material("pegboard", pegboard_sheet(), 1)
    hx, hy = 1.6 * R, 1.0 * R
    s.room(hx, hy, 2.4 * R, "wall", "floor", "ceiling")
    poly, z = table(s, "top", 0, hy - .3 * R, 1.8, .6, .9, shelf=True)
    s.build_surface_poly("top", [poly], z)
    x, y, lower, upper = .9 * R, hy - .05, z + 5, z + .7 * R
    s.quad("pegboard", [(-x, y, lower), (x, y, lower), (x, y, upper), (-x, y, upper)],
           uv=[(0, 1), (2.3, 1), (2.3, 0), (0, 0)])
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": "Tools/Art/Stages/Concepts/garage.png"})


# Floors ------------------------------------------------------------------

def rectangular_wall(s, key, hx, hy, thickness, z, height):
    """Continuous positive-thickness walls outside a rectangular build area."""
    e = thickness
    for (x0, y0, x1, y1) in [(-hx - e, -hy - e, hx + e, -hy), (-hx - e, hy, hx + e, hy + e),
                             (-hx - e, -hy, -hx, hy), (hx, -hy, hx + e, hy)]:
        s.box(key, (x0, y0, z), (x1, y1, z + height), faces="tnsew")


def play_mat(round_rug=False):
    """Open floor mats inside continuous toy edging, not rows of separated blocks."""
    s = Stage("round-rug" if round_rug else "kids-room", "丸いラグ" if round_rug else "子供部屋のプレイマット")
    lit_room(s, 3.0, 2.6, wall_rgb=(244, 230, 170) if round_rug else (196, 222, 236), window=(-.4, .4, .9, 1.9))
    s.material("edge", stripe_sheet([(230, 92, 82), (80, 150, 220), (246, 200, 70)]), 12)
    z = .012 * R
    if round_rug:
        s.material("mat", concentric_sheet(), 1)
        r = .7 * R
        poly = circle_poly(0, 0, r, 48)
        s.build_surface_poly("mat", [poly], z, uv=lambda x, y: ((x + r) / (2 * r), (r - y) / (2 * r)))
        s.prism("mat", 0, 0, 0, z, r, sides=48, top=False)
        stripes_ring(s, "edge", r, r + 4, 0, 6, sides=48, bands=12)
    else:
        s.material("mat", rug_sheet(field=(244, 206, 86), stripe=(110, 192, 226), band=(0, .06)), 1)
        mx, my = .6 * R, .5 * R
        s.build_surface("mat", -mx, -my, mx, my, z)
        s.surface["uv"] = lambda x, y: ((x + mx) / (2 * mx), (my - y) / (2 * my))
        rectangular_wall(s, "edge", mx, my, 4, 0, 6)
    s.write({"lighting": "indoor_day", "concept": f"Tools/Art/Stages/Concepts/{s.id}.png"})


# Outdoors ----------------------------------------------------------------

def garden():
    """A 2.0 x 1.4 m lawn bed (100 x 70 m) inside 10 cm brick edging."""
    s = Stage("garden-day", "庭の芝生")
    s.boundary = "wall"
    s.material("lawn", graded(photo_sheet("leafy_grass"), (120, 186, 70), .8), .4 * R)
    s.material("brick", graded(photo_sheet("red_brick_03"), (170, 92, 70), .8), .3 * R)
    s.material("soil", flat_sheet((112, 82, 58)), 10)
    s.material("hedge", hedge_sheet(), 8)
    hx, hy = 1.0 * R, .7 * R
    s.build_surface("lawn", -hx, -hy, hx, hy, 0.0)
    e = .1 * R
    for (x0, y0, x1, y1) in [(-hx - e, -hy - e, hx + e, -hy), (-hx - e, hy, hx + e, hy + e), (-hx - e, -hy, -hx, hy), (hx, -hy, hx + e, hy)]:
        s.box("brick", (x0, y0, 0), (x1, y1, .1 * R), faces="tnsew")
    s.quad("soil", [(-2.2 * R, -2.2 * R, -.01), (2.2 * R, -2.2 * R, -.01), (2.2 * R, 2.2 * R, -.01), (-2.2 * R, 2.2 * R, -.01)])
    s.box("hedge", (-2.2 * R, 1.6 * R, 0), (2.2 * R, 2.0 * R, 1.2 * R), faces="tnsew")
    s.write({"lighting": "outdoor_day", "concept": "Tools/Art/Stages/Concepts/garden-day.png"})


def stripes_ring(s, key, r_in, r_out, z0, z1, sides=64, bands=12):
    a = np.linspace(0, 2 * np.pi, sides, endpoint=False)
    out = [(r_out * np.cos(t), r_out * np.sin(t)) for t in a]
    inn = [(r_in * np.cos(t), r_in * np.sin(t)) for t in a]
    for i in range(sides):
        j = (i + 1) % sides
        u0, u1 = bands * i / sides, bands * (i + 1) / sides
        s.quad(key, [(*out[i], z0), (*out[j], z0), (*out[j], z1), (*out[i], z1)], uv=[(u0, 1), (u1, 1), (u1, 0), (u0, 0)])
        s.quad(key, [(*inn[j], z0), (*inn[i], z0), (*inn[i], z1), (*inn[j], z1)], uv=[(u1, 1), (u0, 1), (u0, 0), (u1, 0)])
        s.quad(key, [(*inn[i], z1), (*out[i], z1), (*out[j], z1), (*inn[j], z1)], uv=[(u0, 1), (u0, 0), (u1, 0), (u1, 1)])


def pool(round_=False):
    """A paddling pool (1.5 x 1.0 m, or 1.2 m round) on a lawn; bath toys float on it as the only footing."""
    s = Stage("round-pool" if round_ else "pool", "丸いビニールプール" if round_ else "庭のビニールプール")
    s.boundary = "fall"
    s.material("lawn", graded(photo_sheet("leafy_grass"), (120, 186, 70), .8), .4 * R)
    s.material("water", water_sheet(), .4 * R)
    s.material("vinyl", stripe_sheet([(226, 70, 70), (248, 246, 244)] if round_ else [(70, 140, 220), (246, 246, 246)]), 1 if round_ else 6)
    s.material("float", flat_sheet((250, 196, 70)), 10)
    s.material("hedge", hedge_sheet(), 8)
    s.quad("lawn", [(-2 * R, -2 * R, 0), (2 * R, -2 * R, 0), (2 * R, 2 * R, 0), (-2 * R, 2 * R, 0)])
    wz, rim_h = .18 * R, .25 * R
    if round_:
        r = .6 * R
        s.build_surface_poly("water", [circle_poly(0, 0, r, 48)], wz, walkable=False)
        stripes_ring(s, "vinyl", r, r + .15 * R, .01, rim_h)
        s.hazard((-r, -r, -20), (r, r, wz + .05))
        for x in (-.3 * R, .3 * R):  # 25 cm ring floats
            s.prism("float", x, 0, wz - .3, wz + .03 * R, .125 * R, sides=24, top=False)
            s.walk_poly("float", circle_poly(x, 0, .125 * R, 24), wz + .03 * R)
    else:
        wx, wy, rim = .75 * R, .5 * R, .12 * R
        s.build_surface("water", -wx, -wy, wx, wy, wz, walkable=False)
        for (x0, y0, x1, y1) in [(-wx - rim, -wy - rim, wx + rim, -wy), (-wx - rim, wy, wx + rim, wy + rim),
                                 (-wx - rim, -wy, -wx, wy), (wx, -wy, wx + rim, wy)]:
            s.box("vinyl", (x0, y0, 0), (x1, y1, rim_h), faces="tnsew")
        s.hazard((-wx, -wy, -20), (wx, wy, wz + .05))
        for x0 in (-.6 * R, .35 * R):  # 25 x 15 cm bath-toy boards
            s.box("float", (x0, -.075 * R, wz - .3), (x0 + .25 * R, .075 * R, wz + .03 * R), faces="nsew")
            s.walk_surface("float", x0, -.075 * R, x0 + .25 * R, .075 * R, wz + .03 * R)
    s.box("hedge", (-2 * R, 1.4 * R, 0), (2 * R, 1.8 * R, 1.2 * R), faces="tnsew")
    s.hazard((-2 * R, -2 * R, -20), (2 * R, 2 * R, .5))
    s.write({"lighting": "outdoor_day", "concept": f"Tools/Art/Stages/Concepts/{s.id}.png"})


# Dioramas: the figure walks inside the model, at the model's scale -----------

def factory_yard():
    """A model factory yard, walled in brick (diorama scale)."""
    s = Stage("factory-yard", "工場の裏手")
    s.boundary = "wall"
    s.material("yard", graded(photo_sheet("concrete_tiles"), (176, 172, 164), .8), 20)
    s.material("brick", graded(photo_sheet("red_brick_03"), (170, 92, 70), .8), 10)
    s.material("coping", flat_sheet((212, 204, 190)), 10)
    s.build_surface("yard", -50, -40, 50, 40, 0.0)
    for (x0, y0, x1, y1) in [(-60, -60, 60, -40), (-60, 40, 60, 60), (-60, -40, -50, 40), (50, -40, 60, 40)]:
        s.quad("yard", [(x0, y0, 0), (x1, y0, 0), (x1, y1, 0), (x0, y1, 0)])
    for (x0, y0, x1, y1) in [(-51, -41, 51, -40), (-51, 40, 51, 41), (-51, -40, -50, 40), (50, -40, 51, 40)]:
        s.box("brick", (x0, y0, 0), (x1, y1, 6.0), faces="nsew")
        s.box("coping", (x0 - .2, y0 - .2, 6.0), (x1 + .2, y1 + .2, 6.4), faces="tnsew")
    s.write({"lighting": "outdoor_day", "concept": "Tools/Art/Stages/Concepts/factory-yard.png"})


def town(octagon=False):
    """A model town on a layout board standing on a 75 cm table; the figure walks the model's streets."""
    s = Stage("octagon-town" if octagon else "model-town", "八角形の台の街" if octagon else "模型の街")
    s.boundary = "fall"
    hx, hy = lit_room(s, 3.6, 3.0, height=2.6, window=(-.5, .5, 1.0, 2.0))
    s.material("plaza", graded(photo_sheet("patio_tiles"), (200, 196, 186), .7), 10)
    s.material("road", road_sheet(), 8)
    s.material("base", graded(photo_sheet("plywood"), (176, 132, 86), .8), 10)
    z = .75 * R
    if octagon:
        board, plaza = regular_poly(0, 0, 54, 8), regular_poly(0, 0, 44, 8)
        s.prism("frame", 0, 0, 0, z - 2, 6, sides=8, top=False)
        hw = hh = 44
    else:
        board, plaza = rect_poly(-56, -53, 56, 53), rect_poly(-50, -40, 50, 40)
        for lx in (-50, 50):
            for ly in (-47, 47):
                s.box("frame", (lx - 2.5, ly - 2.5, 0), (lx + 2.5, ly + 2.5, z - 2), faces="nsew")
        hw, hh = 50, 40
    s.slab("base", board, z - 2, z, bottom=True)
    # The board's rim (outside the plaza) is drawn here; the plaza is the build surface.
    s.build_surface_poly("plaza", [plaza], z)
    pts_b, pts_p = board, plaza
    if not octagon:
        for (x0, y0, x1, y1) in [(-56, -53, 56, -40), (-56, 40, 56, 53), (-56, -40, -50, 40), (50, -40, 56, 40)]:
            s.quad("plaza", [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)])
    else:
        for i in range(8):
            a0, a1 = pts_b[i], pts_b[(i + 1) % 8]
            b0, b1 = pts_p[i], pts_p[(i + 1) % 8]
            s.quad("plaza", [(*a0, z), (*a1, z), (*b1, z), (*b0, z)])
    s.quad("road", [(-4, -hh, z + .02), (4, -hh, z + .02), (4, hh, z + .02), (-4, hh, z + .02)], uv=[(0, hh / 4), (1, hh / 4), (1, 0), (0, 0)])
    s.quad("road", [(-hw, -4, z + .02), (hw, -4, z + .02), (hw, 4, z + .02), (-hw, 4, z + .02)], uv=[(0, 0), (0, hw / 4), (1, hw / 4), (1, 0)])
    floor_hazard(s, hx, hy)
    s.write({"lighting": "indoor_day", "concept": f"Tools/Art/Stages/Concepts/{s.id}.png"})


def assembly_table():
    """A 3.6 x 2.1 m joinery table: 180 x 105 game metres."""
    s = Stage("assembly-table", "大型の組立作業台")
    s.boundary = "fall"
    lit_room(s, 5.6, 4.6, height=2.8, wall_rgb=(216, 226, 222), window=(-.85, .85, 1.0, 2.3))
    s.material("deck", graded(photo_sheet("plywood"), (195, 164, 112), .75), .75 * R)
    poly, z = table(s, "deck", 0, 0, 3.6, 2.1, .9, shelf=True)
    s.build_surface_poly("deck", [poly], z)
    floor_hazard(s, 2.8 * R, 2.3 * R)
    s.write({"lighting": "indoor_day"})


def gym_mat():
    """A 4 x 3 m gym mat with continuous padded edging: 200 x 150 game metres."""
    s = Stage("gym-mat", "体育室の大型マット")
    lit_room(s, 6.8, 5.8, height=3.2, wall_rgb=(222, 225, 234), window=(-1.2, 1.2, 1.3, 2.7))
    s.material("mat", rug_sheet(field=(72, 140, 164), stripe=(235, 231, 205), band=(.035, .057)), 1)
    s.material("edge", flat_sheet((47, 77, 109)), 12)
    s.build_surface_poly("mat", [rect_poly(-100, -75, 100, 75)], .75,
                         uv=lambda x, y: ((x + 100) / 200, (75 - y) / 150))
    rectangular_wall(s, "edge", 100, 75, 3, 0, 5)
    s.write({"lighting": "indoor_day"})


def depot_plaza():
    """An unoccupied paved diorama yard: 220 x 160 game metres."""
    s = Stage("depot-plaza", "大型の舗装ヤード")
    s.material("paving", graded(photo_sheet("concrete_tiles"), (192, 192, 182), .75), 14)
    s.material("edge", graded(photo_sheet("red_brick_03"), (139, 111, 90), .75), 10)
    s.build_surface("paving", -110, -80, 110, 80, 0)
    rectangular_wall(s, "edge", 110, 80, 2, 0, 6)
    s.write({"lighting": "outdoor_day"})


BUILDERS = {
    "assembly-table": assembly_table, "gym-mat": gym_mat, "depot-plaza": depot_plaza,
    "workbench-day": lambda: workbench(False), "workbench-night": lambda: workbench(True),
    "round-table": round_table, "dining-table": dining, "twin-desks": twin_desks,
    "kitchen-counter": kitchen_counter, "l-counter": l_counter, "bathroom": bathroom, "garage": garage,
    "kids-room": lambda: play_mat(False), "round-rug": lambda: play_mat(True),
    "garden-day": garden, "pool": lambda: pool(False), "round-pool": lambda: pool(True),
    "factory-yard": factory_yard, "model-town": lambda: town(False), "octagon-town": lambda: town(True),
}

if __name__ == "__main__":
    for name in sys.argv[1:] or BUILDERS:
        BUILDERS[name]()
