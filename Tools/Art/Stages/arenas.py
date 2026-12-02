# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Build the five fixed team arenas in game metres."""
import math

import numpy as np
from PIL import Image, ImageDraw

from stage import ROOT, Stage, checker_sheet, circle_poly, flat_sheet, rect_poly, stripe_sheet


class Arena(Stage):
    def __init__(self, arena_id, name, floor, trim, accents):
        super().__init__(arena_id, name)
        floor_dark = tuple(int(c * .9) for c in floor)
        self.material("floor", checker_sheet(floor, floor_dark, cells=4, size=512,
                                             grout=tuple(int(c * .68) for c in floor), grout_px=3), 12)
        self.material("steel", checker_sheet((109, 122, 132), (104, 116, 126), cells=2, size=256,
                                             grout=(75, 84, 93), grout_px=3), 3.2)
        self.material("rubber", flat_sheet((44, 48, 52)), 4)
        self.material("paper", stripe_sheet(((235, 225, 196), (196, 190, 162), (240, 229, 203),
                                            (209, 199, 174)), size=256), 2.4)
        self.material("hazard", stripe_sheet(((231, 168, 55), (53, 55, 57)), size=256), 1.3)
        self.material("glass", flat_sheet((102, 172, 178)), 4)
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

    def shelter(self, x, y, side, team):
        """Roofed gate with two dogleg exits. The roof is cut away on the chart."""
        roof = 3.45
        rear = x + side * 3.85
        front = x - side * 4.45
        lo, hi = sorted((front, rear))
        self.block((rear-.45, y-6.5, rear+.45, y+6.5), roof, team)
        for sign in (-1, 1):
            end = y + sign * 6.1
            for px in (front, rear):
                self.block((px-.32, end-.32, px+.32, end+.32), roof, "steel")
            # Waist-high benches along the rear leave both gates open.
            self.block((rear-.85, end-1.45, rear+.85, end+.9), .95, "trim")
        self.box("trim", (lo-.75, y-7, roof), (hi+.75, y+7, roof+.32))
        self.box(team, (lo-.78, y-7.08, roof+.32), (hi+.78, y+7.08, roof+.48))
        for beam_y in (-4, 0, 4):
            self.box("steel", (lo, y+beam_y-.14, roof-.28), (hi, y+beam_y+.14, roof))

    def rack(self, bounds, key, *, shelves=3, height=3.65):
        """An industrial storage rack with solid stock at body height."""
        x0, y0, x1, y1 = bounds
        self.block((x0+.28, y0+.28, x1-.28, y1-.28), 1.36, key)
        for x in (x0, x1-.22):
            for y in (y0, y1-.22):
                self.block((x, y, x+.22, y+.22), height, "steel")
        for level in range(shelves):
            z = height * (level + 1) / shelves
            self.box("steel", (x0-.1, y0-.1, z-.14), (x1+.1, y1+.1, z))
            for i in range(3):
                x = x0 + (x1-x0) * (i+.5) / 3
                w = (x1-x0)/8
                self.box(key, (x-w, y0+.32, z), (x+w, y1-.32, z+.38 + .14*(i%2)))

    def railing(self, a, b, z, key="steel", height=1.06):
        dx, dy = b[0]-a[0], b[1]-a[1]
        length = math.hypot(dx, dy)
        nx, ny = -dy/length*.08, dx/length*.08
        for level in (z+.38, z+height):
            self.quad(key, [(a[0]+nx,a[1]+ny,level-.075), (b[0]+nx,b[1]+ny,level-.075),
                            (b[0]+nx,b[1]+ny,level+.075), (a[0]+nx,a[1]+ny,level+.075)])
            self.quad(key, [(b[0]-nx,b[1]-ny,level-.075), (a[0]-nx,a[1]-ny,level-.075),
                            (a[0]-nx,a[1]-ny,level+.075), (b[0]-nx,b[1]-ny,level+.075)])
        count = max(2, math.ceil(length/2.4))
        for i in range(count+1):
            x, y = a[0]+dx*i/count, a[1]+dy*i/count
            self.box(key, (x-.075,y-.075,z), (x+.075,y+.075,z+height+.075))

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
    # The press bridges the quick cross-lane. Columns and stacked paper break
    # the line of sight before either raised service deck comes into view.
    for x in (-7.2, 7.2):
        for y in (-3.8, 3.8):
            arena.block((x-.55,y-.58,x+.55,y+.58), 5.4, "steel")
            arena.box("hazard", (x-.62,y-.65,.5), (x+.62,y+.65,1.2))
        arena.box("steel", (x-.76,-4.5,4.97), (x+.76,4.5,5.58))
        for y in (-2.7, 0, 2.7):
            arena.prism("rubber", x, y, 5.3, 6.4, .52, sides=16)
    arena.box("trim", (-8,-4.7,4.65), (8,4.7,5.12))
    arena.box("accent", (-6.8,-4.2,5.12), (6.8,4.2,6.15))
    arena.box("paper", (-5.6,-4.24,5.4), (5.6,-4.17,5.77))
    # The press has an inspection deck above its ground-level through lane.
    arena.deck((-4, -3.15, 4, 3.15), 2.4)
    for edge in (-3, 3):
        arena.railing((-3.8, edge), (3.8, edge), 2.4)
    arena.scanner = [0, 0, 2.4]
    for side, key in ((-1, "red"), (1, "blue")):
        arena.shelter(side*35, side*19, side, key)
        def mirror(x0, y0, x1, y1):
            return (x0, y0, x1, y1) if side == 1 else (-x1, -y1, -x0, -y0)

        for step in range(8):
            far = 20 - step*2
            arena.deck(mirror(far-2, .9, far, 2.95), (step+1)*.3)

        arena.block(mirror(29, 11, 31, 23), 2.8, key)
        arena.block(mirror(18, 21, 23, 26), 1.1, "accent")
        arena.block(mirror(5, 5, 13, 12), 3.1)
        for x in (6.5, 10.5):
            lo, y0, hi, y1 = mirror(x, 6, x+1.4, 11)
            arena.box("accent", (lo, y0, 3.1), (hi, y1, 3.45))
        arena.rack(mirror(14, 17, 17, 23), "paper")
        arena.rack(mirror(2, 19, 8, 22), "paper", height=2.75)
        arena.block(mirror(25, 1, 28, 8), 2.05, key)
        arena.block(mirror(34, -9, 39, -6), 1.05, "paper")
        arena.deck(mirror(18, -25, 30, -14), 2.4)
        for y in (-24.7, -14.3):
            a, b = ((30*side, y*side), (20*side, y*side))
            arena.railing(a, b, 2.4)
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
    # The spindle and stepped platter silhouette identify the hole from either side.
    for bottom, top, radius, key in ((-.5,.9,17.8,"rubber"),(.9,1.25,15.9,"steel"),
                                     (1.25,1.65,13.8,"rubber"),(1.65,2.1,7.8,"accent"),
                                     (2.1,8.5,1.8,"steel"),(8.5,9.1,2.3,"accent")):
        arena.prism(key, 0, 0, bottom, top, radius, sides=64)
    for i in range(16):
        angle = 2*math.pi*i/16
        x,y = 16*math.cos(angle), 16*math.sin(angle)
        arena.prism("steel", x,y,.8,1.2,.26,sides=8)
    arena.seats("red", -37, 1, 0)
    arena.seats("blue", 37, 1, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        arena.shelter(37*side, 1, side, key)
        x = 30 * side
        arena.block((x-1, -7, x+1, 7), 2.8, key)
        # Offset the north exit so the scanner terrace cannot see the outer seat.
        lo, hi = sorted((29.5*side, 34.5*side))
        arena.block((lo, 9.6, hi, 10.4), 2.65, key)
        x = 15 * side
        arena.rack((x-2.15, -36, x+2.15, -27), "rubber", height=3.25)
        x = 26*side
        arena.block((x-1.65, -25, x+1.65, -21), 2.35, "trim")
        x = 30*side
        arena.block((x-1.1, 13, x+1.1, 19), 1.05, "accent")
        x = 19*side
        arena.block((x-1.8, 24, x+1.8, 27), 1.05, "steel")
    arena.deck((-7, 28, 7, 38), 1.8)
    arena.railing((-6.6, 37.8), (6.6, 37.8), 1.8)
    arena.railing((-6.6, 28.2), (6.6, 28.2), 1.8)
    for x in (-5, 5):
        arena.box("steel", (x-.55, 36.3, 1.8), (x+.55, 37.2, 4.45))
    arena.box("accent", (-5.7,36.2,4.29), (5.7,37.3,4.64))
    for step in range(6):
        lo = 17 - step * (10 / 6)
        hi = lo - (10 / 6)
        arena.deck((hi, 30, lo, 36), (step+1)*.3)
        arena.deck((-lo, 30, -hi, 36), (step+1)*.3)
    arena.scanner = [0, 33, 1.8]
    return arena


def station():
    arena = Arena("BlockStation", "積み木の車庫", (183, 139, 117), (74, 71, 94), (227, 194, 98))
    bounds = (-46, -26, 46, 24)
    arena.build_surface("floor", *bounds, 0)
    arena.edge(rect_poly(*bounds), 5)
    arena.seats("red", -37, -13, 0)
    arena.seats("blue", 37, -13, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        arena.shelter(37*side, -13, side, key)
        x = 28 * side
        arena.block((x-1, -18, x+1, -2), 2.6, key)
        arena.rack((x-2.2, 4, x+2.2, 8), key, height=2.8)

        # A pair of toy maintenance wagons shelter the low return aisle.
        x = 16 * side
        arena.block((x-4.4, -21, x+4.4, -17), 1.05, "steel")
        arena.box("accent", (x-4.5, -21.12, .77), (x+4.5, -16.88, .96))
        for wheel in (-3.3, 3.3):
            for y in (-20.55, -17.45):
                arena.prism("rubber", x+wheel, y, .05, .49, .68, sides=12)
        for bin_x in (-2.6, 2.6):
            arena.box(key, (x+bin_x-1.15, -20.6, 1.05), (x+bin_x+1.15, -18.2, 1.69))

        x = 10 * side
        arena.block((x-2.1, -7, x+2.1, -4.6), 1.04, "accent")
        arena.rack((x-2, 19.3, x+2, 22.3), "paper", height=2.1)

        # Both teams can walk onto the platform through six matching treads.
        for step in range(6):
            far = 21 - step*2
            lo, hi = sorted((side*(far-2), side*far))
            arena.deck((lo, 10, hi, 16), (step+1)*.3)

    arena.deck((-9, 7, 9, 21), 1.8)
    for y in (7.2, 20.8):
        arena.railing((-8.7, y), (8.7, y), 1.8)
    for x in (-5.2, 5.2):
        for y in (8.7, 19.3):
            arena.block((x-.24, y-.24, x+.24, y+.24), 5.4, "steel")
    for i in range(6):
        x = -6 + 2*i
        arena.box("accent" if i%2==0 else "trim", (x, 8.2, 5.36), (x+2, 19.8, 5.64))
    arena.box("glass", (-3.9, 19.4, 3.88), (3.9, 19.7, 4.55))
    arena.scanner = [0, 13, 1.8]
    return arena


def bindery():
    arena = Arena("Bindery", "製本棚の回廊", (183, 149, 114), (83, 55, 47), (180, 113, 62))
    arena.material("spines", stripe_sheet(((151, 72, 63), (190, 150, 88), (74, 109, 129),
                                            (212, 185, 139), (88, 128, 99)), size=256), 1.6)
    outline = [(-46,-23),(-35,-32),(35,-32),(46,-23),(46,23),(35,32),(-35,32),(-46,23)]
    arena.build_surface_poly("floor", [outline], 0)
    arena.edge(outline, 5)
    arena.seats("red", -39, 1, 0)
    arena.seats("blue", 39, -1, math.pi)
    for side, key in ((-1, "red"), (1, "blue")):
        arena.shelter(39*side, -side, side, key)
        x = 31 * side
        arena.block((x-1,-9,x+1,9), 3, key)
        x = 15 * side
        y = -10 * side
        arena.block((x-4,y-6,x+4,y+6), 3.4)
        for spine in (-4, 0, 4):
            arena.box("accent", (x-3.5, y+spine-1, 3.4), (x+3.5, y+spine+1, 3.65))
        arena.rack((x-5,-y-2,x+5,-y+2), "paper", height=2.7)
        x, y = 24*side, -19*side
        arena.rack((x-3.4,y-1.6,x+3.4,y+1.6), key, height=3.75)
        x, y = 8*side, 5*side
        arena.block((x-1.4,y-3.1,x+1.4,y+3.1), 1.04, "accent")
        x, y = 9*side, 23*side
        arena.rack((x-2.2,y-1.45,x+2.2,y+1.45), "paper", height=3.15)

        # Opposed solid backs break the direct sightline across the short S-aisle.
        # Both ends also connect to the wider return aisles along the long walls.
        x, y = 4.6*side, 3.8*side
        arena.rack((x-1.15, y-6.4, x+1.15, y+6.4), "spines", height=3.25)
        arena.block((x-.19, y-6.4, x+.19, y+6.4), 3.25, "trim")
    # The proofing bridge leaves standing headroom above the short S-aisle.
    arena.deck((-2.9, -2.6, 2.9, 2.6), 2.4)
    for x in (-2.8, 2.8):
        arena.railing((x, -2.5), (x, 2.5), 2.4)
    for side in (-1, 1):
        x0, x1 = sorted((side*1.05, side*2.85))
        for step in range(8):
            far = 11 - step*1.05
            y0, y1 = sorted((side*(far-1.05), side*far))
            arena.deck((x0, y0, x1, y1), (step+1)*.3)
    arena.scanner = [0, 0, 2.4]

    # Both bypasses go through covered book-loading bays at ground level.
    for end in (-1, 1):
        y0, y1 = sorted((12.2*end, 19.5*end))
        for x in (-3.65, 3.65):
            arena.block((x-.43, y0+.36, x+.43, y0+1.26), 4.7, "steel")
            arena.block((x-.43, y1-1.26, x+.43, y1-.36), 4.7, "steel")
        arena.box("paper", (-4.4,y0,4.6), (4.4,y1,5.25))
    return arena


def circuit_sheet():
    size = 512
    image = Image.new("RGB", (size, size), (68, 105, 83))
    draw = ImageDraw.Draw(image)
    for i in range(0, size, 32):
        draw.line((0, i, size, i), fill=(76, 115, 90), width=1)
        draw.line((i, 0, i, size), fill=(76, 115, 90), width=1)
    for offset in (0, 256):
        for i in range(4):
            x = offset + 26 + i*15
            y = 109 + i*13
            draw.line(((x, 43), (x, y), (x+48, y+48), (x+100, y+48)),
                      fill=(163, 159, 109), width=3)
            for px, py in ((x, 43), (x+100, y+48)):
                draw.ellipse((px-5, py-5, px+5, py+5), outline=(193, 177, 125), width=2)
        draw.rectangle((offset+28, 261, offset+203, 414), outline=(130, 147, 110), width=2)
        for i in range(6):
            x = offset + 42 + i*28
            draw.rectangle((x, 405, x+11, 431), fill=(164, 141, 94))
    return image


def radio():
    arena = Arena("RadioBench", "ラジオ試験台", (91, 130, 102), (47, 72, 59), (226, 202, 136))
    arena.material("floor", circuit_sheet(), 14)
    arena.material("copper", flat_sheet((175, 91, 54)), 4)
    arena.material("gauge", flat_sheet((224, 199, 135)), 3)
    bounds = (-45, -27, 45, 27)
    arena.build_surface("floor", *bounds, 0)
    arena.edge(rect_poly(*bounds), 5)
    arena.seats("red", -37, 1, 0)
    arena.seats("blue", 37, 1, math.pi)
    arena.deck((-7, -6, 7, 6), 12)
    for side, key in ((-1, "red"), (1, "blue")):
        arena.shelter(37*side, 1, side, key)
        x = 29 * side
        arena.block((x-1,-8,x+1,8), 2.8, key)
        x = 16 * side
        arena.rack((x-3,12,x+3,17), "glass", height=3.35)
        arena.rack((x-3,-17,x+3,-12), "rubber", height=3.45)
        x = 24*side
        arena.block((x-1.1, 6, x+1.1, 10), 1.03, key)
        arena.block((x-1.1, -14, x+1.1, -9), 2.45, "steel")
        x = 8*side
        for y in (-20, 19):
            arena.block((x-1.2,y-1.45,x+1.2,y+1.45), 2.3, "accent")
            for level, radius in ((2.3,.87),(2.56,.74),(2.82,.62),(3.08,.49)):
                arena.prism("steel",x,y,level,level+.18,radius,sides=16)
        arena.jump_pad(15*side, 1, 0, (3*side, 1, 12))
        x = 4 * side
        for y in (-4.8, 4.8):
            arena.block((x-.94,y-.89,x+.94,y+.89), .52, "hazard")
            arena.block((x-.57,y-.53,x+.57,y+.53), 11.4, "steel")
            for z in (2.65, 5.35, 8.05, 10.75):
                arena.box("trim", (x-.71,y-.61,z), (x+.71,y+.61,z+.25))
            arena.prism("steel", x, y, 12, 12.24, .41, sides=12)
        arena.prism("trim", x, -4.8, 12.24, 14.8, .37, sides=8)
    arena.railing((-6.6, 5.75), (6.6, 5.75), 12, key="hazard")
    arena.railing((-6.6, -5.75), (6.6, -5.75), 12, key="hazard")
    # The ground route ducks under consoles north and south; both pad
    # trajectories run through the clear centre and enter from open ends.
    for y in (-11, 12):
        for x in (-4.8, 4.8):
            arena.block((x-.55, y-1.6, x+.55, y+1.6), 3.4, "steel")
        arena.box("trim", (-5.55,y-1.85,3.3), (5.55,y+1.85,4.25))
        arena.box("glass", (-4.27,y-1.88,3.58), (4.27,y-1.81,4.08))
        for x in (-3.1,-1.05,1.05,3.1):
            arena.prism("accent", x,y,4.25,4.52,.36,sides=12)
            arena.box("gauge", (x-.45,y-1.916,3.56), (x+.45,y-1.877,3.91))
            arena.box("rubber", (x-.015,y-1.936,3.59), (x+.02,y-1.915,3.87))
        for i in range(12):
            x = -4.4 + i*.77
            arena.box("copper", (x,y+.47,4.25), (x+.18,y+1.42,4.65))
    for x in (-.35, .35):
        for y in (-25.9, 25.9):
            arena.box("copper", (-44, y+x-.07, .08), (44, y+x+.07, .22))
    arena.scanner = [0, 1, 12]
    return arena


if __name__ == "__main__":
    for create in (printing, records, station, bindery, radio):
        create().export()
