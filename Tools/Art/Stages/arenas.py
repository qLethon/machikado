# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Build the five fixed team arenas in game metres."""
import math

import numpy as np
from PIL import Image, ImageDraw

from stage import ROOT, Stage, circle_poly, flat_sheet, rect_poly, stripe_sheet


class Arena(Stage):
    def __init__(self, arena_id, name, floor, trim, accents):
        super().__init__(arena_id, name)
        self.material("floor", stripe_sheet((floor, trim, floor, floor), axis=0), 16)
        self.material("trim", flat_sheet(trim), 12)
        self.material("accent", flat_sheet(accents), 12)
        self.material("red", flat_sheet((158, 74, 59)), 10)
        self.material("blue", flat_sheet((47, 110, 147)), 10)
        self.cover = []
        self.spawns = []
        self.scanner = None
        self.ring_radii = None

    def block(self, bounds, height, key="trim"):
        x0, y0, x1, y1 = bounds
        self.box(key, (x0, y0, 0), (x1, y1, height))
        self.cover.append((bounds, height, key))

    def deck(self, bounds, height, key="accent"):
        x0, y0, x1, y1 = bounds
        self.box(key, (x0, y0, height - .6), (x1, y1, height), faces="nsewb")
        self.walk_surface(key, *bounds, height)

    def edge(self, points, height=2.2):
        for a, b in zip(points, points[1:] + points[:1]):
            self.quad("trim", [(*a, -.2), (*b, -.2), (*b, height), (*a, height)])
            self.quad("trim", [(*b, -.2), (*a, -.2), (*a, height), (*b, height)])

    def seats(self, team, x, y, yaw):
        for row in range(2):
            for seat in (2, 1, 3, 0, 4):
                distance = row * -2.4
                lateral = (seat - 2) * 2.2
                self.spawns.append({
                    "team": team,
                    "position": [round(x + distance * math.cos(yaw) - lateral * math.sin(yaw), 3),
                                 round(y + distance * math.sin(yaw) + lateral * math.cos(yaw), 3), 0],
                    "yaw_rad": yaw,
                })

    def navigation(self):
        cells, elev = super().navigation()
        if self.ring_radii is not None:
            # The mesh uses adjoining sectors. Sample clearance against the
            # two real boundaries so the sector seams don't cut bot routes.
            inner, outer = self.ring_radii
            row, col = np.indices(cells.shape)
            distance = np.hypot(2 * col + 1 - self.grid, self.grid - 1 - 2 * row)
            cells[(inner + .6 <= distance) & (distance <= outer * math.cos(math.pi / 32) - .6)] = 2
        for (x0, y0, x1, y1), height, _ in self.cover:
            for row, col in zip(*cells.nonzero()):
                x, y = 2 * col + 1 - self.grid, self.grid - 1 - 2 * row
                if elev[row, col] < height and x0-.6 < x < x1+.6 and y0-.6 < y < y1+.6:
                    cells[row, col] = 0
        for spawn in self.spawns:
            x, y, _ = spawn["position"]
            assert cells[int((self.grid-y)//2), int((self.grid+x)//2)], spawn
        return cells, elev

    def chart(self, cells, size=1200):
        image = super().chart(cells, size)
        draw = ImageDraw.Draw(image)

        def pixel(x, y):
            return ((x + self.grid) * size / (2 * self.grid), (self.grid - y) * size / (2 * self.grid))

        if self.ring_radii is not None:
            inner, outer = self.ring_radii
            floor = self.materials["floor"][0].getpixel((0, 0))
            for radius, color in ((outer, floor), (inner, "#2b3138")):
                draw.polygon([pixel(x, y) for x, y in circle_poly(0, 0, radius, 32)],
                             fill=color, outline="#f4efe2", width=4)
            for polygon, _, _, _ in self.walks:
                draw.polygon([pixel(x, y) for x, y in polygon], fill="#e8e2d2", outline="#f4efe2", width=3)

        for (x0, y0, x1, y1), _, key in self.cover:
            color = self.materials[key][0].getpixel((0, 0))
            draw.rectangle((pixel(x0, y1), pixel(x1, y0)), fill=color, outline="#1b232b", width=3)
        for pad in self.pads:
            x, y = pixel(*pad["center"][:2])
            draw.ellipse((x-14, y-14, x+14, y+14), fill="#ffce3c", outline="#1b232b", width=4)
        return image

    def overview(self, size=(700, 252)):
        """Draw the arena from its exported surfaces for the map selector."""
        camera = np.array([.23, -1, .95])
        camera /= np.linalg.norm(camera)
        right = np.array([-camera[1], camera[0], 0])
        right /= np.linalg.norm(right)
        projection = np.stack((right, -np.cross(camera, right)), axis=1)
        faces = []
        for key, parts in self.parts.items():
            color = self.materials[key][0].getpixel((0, 0))
            for triangle in np.concatenate(parts):
                xyz, normal = triangle[:, :3], triangle[0, 5:]
                if normal @ camera <= 0:
                    continue
                light = .65 + .35 * max(0, normal @ np.array([-.3, -.45, .84]))
                depth = -math.inf if key == "floor@walk" else xyz.mean(0) @ camera
                faces.append((depth, xyz @ projection, tuple(int(c * light) for c in color)))
        points = np.concatenate([face[1] for face in faces])
        lo, hi = points.min(0), points.max(0)
        scale = min((np.array(size) - 20) / (hi - lo))
        canvas = Image.new("RGB", size, "#202d34")
        draw = ImageDraw.Draw(canvas)
        for _, face, color in sorted(faces, key=lambda face: face[0]):
            screen = (face - (lo + hi) / 2) * scale + np.array(size) / 2
            draw.polygon([tuple(p) for p in screen], fill=color)
        return canvas

    def export(self):
        self.hazard((-60, -60, -1000), (60, 60, -.7))
        manifest = {"authored_spawns": self.spawns, "chart": {"center": [0, 0], "extent": 60}}
        if self.scanner is not None:
            manifest["scanner_spot"] = self.scanner
        out = self.write(manifest, out=ROOT / "Content/District" / self.id)
        if self.grid != manifest["chart"]["extent"]:
            raise ValueError("Arena chart and navigation extent disagree")
        selector = Image.new("RGB", (1280, 720), "#1d272d")
        selector.paste(self.overview().resize((350, 126), Image.Resampling.LANCZOS), (74, 88))
        with Image.open(out / "chart.png") as chart:
            selector.paste(chart.resize((584, 584), Image.Resampling.LANCZOS), (574, 72))
        selector.save(out / "selector.png")


def printing():
    arena = Arena("PrintShop", "印刷工房", (188, 174, 147), (67, 70, 57), (222, 183, 106))
    bounds = (-46, -30, 46, 30)
    arena.build_surface("floor", *bounds, 0)
    arena.edge(rect_poly(*bounds), 5)
    arena.seats("red", -35, -19, 0)
    arena.seats("blue", 35, 19, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        def mirror(x0, y0, x1, y1):
            return (x0, y0, x1, y1) if side == 1 else (-x1, -y1, -x0, -y0)

        arena.block(mirror(29, 11, 31, 23), 2.8, key)
        arena.block(mirror(18, 21, 23, 26), 1.1, "accent")
        arena.block(mirror(5, 5, 13, 12), 3.1)
        for x in (6.5, 10.5):
            lo, y0, hi, y1 = mirror(x, 6, x+1.4, 11)
            arena.box("accent", (lo, y0, 3.1), (hi, y1, 3.45))
        arena.deck(mirror(18, -25, 30, -14), 2.4)
        for step in range(8):
            arena.deck(mirror(2+step*2, -22, 4+step*2, -18), (step+1)*.3)
    return arena


def records():
    arena = Arena("RecordRoom", "レコード修理室", (95, 104, 112), (43, 49, 64), (91, 195, 173))
    arena.ring_radii = (19, 46)
    inner_radius, outer_radius = arena.ring_radii
    outer = circle_poly(0, 0, outer_radius, 32)
    inner = circle_poly(0, 0, inner_radius, 32)
    ring = [[outer[i], outer[(i+1)%32], inner[(i+1)%32], inner[i]] for i in range(32)]
    arena.build_surface_poly("floor", ring, 0)
    arena.edge(outer, 5)
    arena.edge(inner, 5)
    arena.prism("accent", 0, 0, -1, 9, 3, sides=16)
    arena.seats("red", -37, 1, 0)
    arena.seats("blue", 37, 1, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        x = 30 * side
        arena.block((x-1, -7, x+1, 7), 2.8, key)
        x = 15 * side
        arena.block((x-2, -36, x+2, -27), 1.1)
    arena.deck((-7, 28, 7, 38), 1.8)
    for step in range(6):
        lo = 17 - step * (10 / 6)
        hi = lo - (10 / 6)
        arena.deck((hi, 30, lo, 36), (step+1)*.3)
        arena.deck((-lo, 30, -hi, 36), (step+1)*.3)
    arena.scanner = [0, 33, 1.8]
    return arena


def station():
    arena = Arena("BlockStation", "積み木の分岐駅", (183, 139, 117), (74, 71, 94), (227, 194, 98))
    outline = [(-46,-24),(-15,-24),(0,-12),(15,-24),(46,-24),(46,-2),
               (18,-2),(10,9),(10,43),(-10,43),(-10,9),(-18,-2),(-46,-2)]
    arena.build_surface_poly("floor", [outline], 0)
    arena.edge(outline, 5)
    arena.seats("red", -37, -13, 0)
    arena.seats("blue", 37, -13, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        x = 28 * side
        arena.block((x-1,-17,x+1,-8), 2.6, key)
        x = 16 * side
        arena.block((x-2,-21,x+2,-16), 1.05)
    arena.deck((-7, 26, 7, 42), 1.8)
    for step in range(6):
        for x in (-5, 1):
            arena.deck((x, 14+step*2, x+4, 16+step*2), (step+1)*.3)
    for x in (-6, 6):
        for y in (30, 38):
            arena.prism("trim", x, y, -.2, 1.2, .65, sides=8)
    arena.scanner = [0, 33, 1.8]
    return arena


def bindery():
    arena = Arena("Bindery", "製本棚の回廊", (183, 149, 114), (83, 55, 47), (180, 113, 62))
    outline = [(-46,-23),(-35,-32),(35,-32),(46,-23),(46,23),(35,32),(-35,32),(-46,23)]
    arena.build_surface_poly("floor", [outline], 0)
    arena.edge(outline, 5)
    arena.seats("red", -39, 1, 0)
    arena.seats("blue", 39, -1, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        x = 31 * side
        arena.block((x-1,-9,x+1,9), 3, key)
        x = 15 * side
        y = -10 * side
        arena.block((x-4,y-6,x+4,y+6), 3.4)
        for spine in (-4, 0, 4):
            arena.box("accent", (x-3.5, y+spine-1, 3.4), (x+3.5, y+spine+1, 3.65))
        arena.block((x-5,-y-2,x+5,-y+2), 1.05, "accent")
    arena.deck((-8, 19, 8, 25), 1.2)
    for step in range(4):
        x = 16-2*step
        arena.deck((x-2, 20, x, 24), (step+1)*.3)
        arena.deck((-x, 20, 2-x, 24), (step+1)*.3)
    return arena


def radio():
    arena = Arena("RadioBench", "ラジオ試験台", (91, 130, 102), (47, 72, 59), (226, 202, 136))
    bounds = (-45, -27, 45, 27)
    arena.build_surface("floor", *bounds, 0)
    arena.edge(rect_poly(*bounds), 5)
    arena.seats("red", -37, 1, 0)
    arena.seats("blue", 37, 1, math.pi)
    arena.deck((-7, -6, 7, 6), 12)
    for side, key in ((-1, "red"), (1, "blue")):
        x = 29 * side
        arena.block((x-1,-8,x+1,8), 2.8, key)
        x = 16 * side
        arena.block((x-3,12,x+3,17), 1.25)
        arena.block((x-3,-17,x+3,-12), 2.3)
        arena.jump_pad(15*side, 1, 0, (3*side, 1, 12))
        x = 4 * side
        arena.block((x-.6,-5.6,x+.6,-4.4), 11.4)
        arena.prism("trim", x, -4.8, 12, 14.8, .37, sides=8)
    arena.scanner = [0, 1, 12]
    return arena


if __name__ == "__main__":
    for create in (printing, records, station, bindery, radio):
        create().export()
