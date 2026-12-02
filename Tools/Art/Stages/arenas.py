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
        self.chart_walls = []
        self.spawns = []
        self.scanner = None

    def block(self, bounds, height, key="trim"):
        x0, y0, x1, y1 = bounds
        self.box(key, (x0, y0, 0), (x1, y1, height))
        self.cover.append((bounds, height, key))

    def deck(self, bounds, height, key="accent"):
        x0, y0, x1, y1 = bounds
        self.box(key, (x0, y0, height - .6), (x1, y1, height), faces="nsewb")
        self.walk_surface(key, *bounds, height)

    def stairs(self, start, stride, width, steps, *, base=0, key="accent"):
        """Build physical treads, with each rise within the runner's step height."""
        x, y = start
        dx, dy = stride
        half_x, half_y = (width / 2, 0) if dy else (0, width / 2)
        for step in range(steps):
            a, b = x + dx * step, y + dy * step
            c, d = a + dx, b + dy
            height = round(base + .3 * (step + 1), 2)
            self.deck((min(a, c)-half_x, min(b, d)-half_y,
                       max(a, c)+half_x, max(b, d)+half_y), height, key)

    def partition(self, axis, fixed, start, end, height, openings=(), key="trim"):
        """Draw a structural wall in sections, leaving floor-level doorways."""
        for door_start, door_end in (*openings, (end, end)):
            if door_start > start:
                bounds = ((start, fixed-.35, door_start, fixed+.35) if axis == "x"
                          else (fixed-.35, start, fixed+.35, door_start))
                self.block(bounds, height, key)
            start = door_end

    def edge(self, points, height=2.2, *, open_edges=()):
        for i, (a, b) in enumerate(zip(points, points[1:] + points[:1])):
            if i in open_edges:
                continue
            if open_edges:
                self.chart_walls.append((a, b))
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
        # The grid has one height per cell. Keep it on the base level so an
        # upper walkway cannot hide the battery route beneath it.
        cells, elev = super().navigation(include_walks=False)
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

        if any(z < 0 for _, z in self.surface["parts"]):
            for polygon, z in self.surface["parts"]:
                if z < 0:
                    draw.polygon([pixel(x, y) for x, y in polygon], fill="#3c5459", outline="#97b0ab", width=3)
            for polygon, _, _, _ in self.walks:
                draw.line([pixel(x, y) for x, y in polygon + polygon[:1]], fill="#f4efe2", width=3)

        for a, b in self.chart_walls:
            draw.line((pixel(*a), pixel(*b)), fill="#1b232b", width=6)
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
        lowest = min(z for _, z in self.surface["parts"])
        self.hazard((-60, -60, -1000), (60, 60, lowest-.7))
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
            arena.block((x-.55,y-.58,x+.55,y+.58), 8.2, "steel")
            arena.box("hazard", (x-.62,y-.65,.5), (x+.62,y+.65,1.2))
        arena.box("steel", (x-.76,-4.5,7.77), (x+.76,4.5,8.38))
        for y in (-2.7, 0, 2.7):
            arena.prism("rubber", x, y, 8.1, 9.2, .52, sides=16)
    arena.box("trim", (-8,-4.7,7.45), (8,4.7,7.92))
    arena.box("accent", (-6.8,-4.2,7.92), (6.8,4.2,8.95))
    arena.box("paper", (-5.6,-4.24,8.2), (5.6,-4.17,8.57))
    # The press has an inspection deck above its ground-level through lane.
    arena.deck((-12, -3.15, 12, 3.15), 4.8, "steel")
    arena.railing((-11.8, -3), (8.6, -3), 4.8)
    arena.railing((-8.6, 3), (11.8, 3), 4.8)
    arena.scanner = [0, 0, 4.8]
    for side, key in ((-1, "red"), (1, "blue")):
        arena.shelter(side*35, side*19, side, key)
        def mirror(x0, y0, x1, y1):
            return (x0, y0, x1, y1) if side == 1 else (-x1, -y1, -x0, -y0)

        arena.stairs((30*side, 2*side), (-1.125*side, 0), 2.2, 16)

        arena.block(mirror(29, 8, 31, 24), 4.3, key)
        arena.block(mirror(18, 21, 23, 26), 1.1, "accent")
        arena.block(mirror(5, 5, 13, 12), 3.1)
        for x in (6.5, 10.5):
            lo, y0, hi, y1 = mirror(x, 6, x+1.4, 11)
            arena.box("accent", (lo, y0, 3.1), (hi, y1, 3.45))
        arena.rack(mirror(14, 17, 17, 23), "paper")
        arena.rack(mirror(2, 19, 8, 22), "paper", height=2.75)
        arena.block(mirror(25, 5.5, 28, 9), 2.05, key)
        arena.block(mirror(34, -9, 39, -6), 1.05, "paper")
        # The roof of each paper warehouse is an upper route to the press.
        # The loading room below has separate entrances front and back.
        arena.deck(mirror(17, -26, 31, -12), 4.8)
        for x0, y0, x1, y1 in ((17,-26,17.6,-22), (17,-17.8,17.6,-12),
                               (30.4,-26,31,-19), (30.4,-15,31,-12),
                               (17,-26,31,-25.4), (17,-12.6,23,-12),
                               (27,-12.6,31,-12)):
            arena.block(mirror(x0,y0,x1,y1), 4.2, "trim")
        arena.rack(mirror(20,-24,27,-22), "paper", height=2.95)
        arena.deck(mirror(9, -16, 17, -12), 4.8, "steel")
        arena.deck(mirror(9, -12, 12, -3.15), 4.8, "steel")
        arena.railing((31*side,-25.6*side),(31*side,-12.4*side),4.8)
        arena.railing((17.3*side,-25.6*side),(30.7*side,-25.6*side),4.8)
        arena.railing((9.1*side,-12*side),(9.1*side,-3.3*side),4.8)
        arena.stairs((9*side,-20*side),(0.5*side,0),3.3,16)
    return arena


def records():
    arena = Arena("RecordRoom", "レコード修理室", (95, 104, 112), (43, 49, 64), (91, 195, 173))
    outer = circle_poly(0, 0, 46, 32)
    arena.build_surface_poly("floor", [outer], 0)
    arena.edge(outer, 5)

    # Four large gates connect the exterior ring and the repair floor.
    inner = circle_poly(0, 0, 19, 32)
    gates = {i for i in range(len(inner)) if i % 8 in (0, 1, 6, 7)}
    arena.edge(inner, 1.8, open_edges=gates)

    # A platform with flat landings at the cardinal points. The entire floor
    # under it is walkable, with columns set back from both crossing lanes.
    platter = [(min(10.5, max(-10.5, x)), min(10.5, max(-10.5, y)))
               for x, y in circle_poly(0, 0, 11, 32)]
    vinyl = Image.new("RGB", (1024, 1024), (52, 60, 69))
    grooves = ImageDraw.Draw(vinyl)
    for radius in range(150, 514, 10):
        grooves.ellipse((512-radius, 512-radius, 512+radius, 512+radius), outline=(75, 91, 96), width=3)
    grooves.ellipse((377,377,647,647), fill=(92, 151, 143), outline=(164, 205, 193), width=4)
    arena.material("vinyl", vinyl, 22)
    arena.slab("steel", platter, 1.8, 2.4)
    arena.walk_poly("vinyl", platter, 2.4, uv=lambda x, y: ((x+11)/22, (11-y)/22))
    for side in (-1, 1):
        arena.stairs((19.3*side, 0), (-1.1*side, 0), 4.4, 8, key="steel")
        for y in (-6.1, 6.1):
            x = 5.5*side
            arena.block((x-.43, y-.43, x+.43, y+.43), 1.8, "steel")
        x = 4.8*side
        arena.box("accent", (x-1.45,-5.4,2.4), (x+1.45,-4.6,3.48))
    for bottom, top, radius, key in ((2.4,2.72,1.9,"steel"), (2.72,3.3,1.4,"rubber"),
                                     (3.3,6.9,.7,"steel"), (6.9,7.15,1.08,"accent")):
        arena.prism(key, 0, 0, bottom, top, radius, sides=32)

    # Follow the tonearm gantry from the platter up to the listening gallery.
    arena.deck((-2.2, 10.5, 2.2, 22), 2.4, "steel")
    arena.stairs((0, 22), (0, 1), 4.4, 6, base=2.4, key="steel")
    for x in (-2.1, 2.1):
        arena.railing((x,10.75),(x,21.8),2.4)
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
    # The north listening gallery and the enclosed south archive create
    # different spaces joined by the open ring on the east and west.
    arena.deck((-7, 28, 7, 39), 4.2)
    arena.partition("x", 28.2, -7, 7, 3.6, ((-2.2, 2.2),), "steel")
    arena.partition("x", 38.8, -7, 7, 3.6, ((-2.2, 2.2),), "steel")
    arena.railing((-6.8, 28.3), (-2.35, 28.3), 4.2)
    arena.railing((2.35, 28.3), (6.8, 28.3), 4.2)
    arena.railing((-6.8, 38.6), (6.8, 38.6), 4.2)
    for x in (-5.8, 5.8):
        for y in (28.8, 38.1):
            arena.box("steel", (x-.24,y-.24,4.2), (x+.24,y+.24,7.7))
    arena.box("accent", (-6.3,28.4,7.6), (6.3,38.5,8.0))
    for side in (-1, 1):
        arena.stairs((23.8*side, 33), (-1.2*side, 0), 5.4, 14)

    arena.partition("x", -30, -13, 13, 4.9, ((-2.6, 2.6),), "rubber")
    arena.partition("x", -39, -13, 13, 4.9, ((-3.2, 3.2),), "trim")
    for x in (-12.8, 12.8):
        arena.partition("y", x, -39, -30, 4.9, ((-37.2, -32.3),), "trim")
        arena.box("accent", (x-.85,-37.4,3.7), (x+.85,-32.1,4.2))
    arena.box("steel", (-13.4,-39.7,4.85), (13.4,-29.6,5.32))
    arena.scanner = [0, 33, 4.2]
    return arena

def station():
    arena = Arena("BlockStation", "積み木の車庫", (183, 139, 117), (74, 71, 94), (227, 194, 98))
    ground = [rect_poly(-48, -12, 48, 12)]
    underground = []
    for lane in (-1, 1):
        y0, y1 = sorted((12*lane, 22*lane))
        for x0, x1 in ((-48, -45), (-35, 35), (45, 48)):
            ground.append(rect_poly(x0, y0, x1, y1))
        for x0, x1 in ((-45, -35), (35, 45)):
            underground.append(rect_poly(x0, y0, x1, y1))
        y0, y1 = sorted((22*lane, 32*lane))
        underground.append(rect_poly(-48, y0, 48, y1))
    arena.build_surface_poly("floor", ground+underground, [0]*len(ground)+[-3]*len(underground))

    # The roof and retaining walls are continuous across the protected routes.
    # Their only openings face the stair halls beside each base.
    for side in (-1, 1):
        x0, x1 = sorted((47.6*side, 48*side))
        arena.box("trim", (x0,-32,-3), (x1,32,5))
        y0, y1 = sorted((31.6*side, 32*side))
        arena.box("trim", (-48,y0,-3), (48,y1,5))

    for lane in (-1, 1):
        near, far = sorted((22*lane, 32*lane))
        arena.deck((-48, near, 48, far), 0, "steel")
        # An inset ceiling panel covers the diagonal join of the roof mesh.
        arena.box("rubber", (-48,near,-.78), (48,far,-.64))
        for x in (-37,-21,-7,7,21,37):
            arena.box("glass",(x-.65,27*lane-.25,-.94),(x+.65,27*lane+.25,-.77))
        y0, y1 = sorted((21.6*lane, 22*lane))
        for x0, x1 in ((-48,-45), (-35,35), (45,48)):
            arena.box("trim", (x0,y0,-3), (x1,y1,.05))

        for side in (-1, 1):
            def hall_box(x0, y0, x1, y1, bottom, top, key):
                left, right = sorted((x0*side, x1*side))
                inside, outside = sorted((y0*lane, y1*lane))
                arena.box(key, (left,inside,bottom), (right,outside,top))

            # Offset the door to the back of the base and turn again at the foot
            # of the stairs. A straight line from the yard cannot reach the hall.
            hall_box(34.65,9.1,35,22,-3,3.4,"steel")
            hall_box(45,12,45.35,22,-3,3.4,"steel")
            hall_box(35,9.1,45.35,9.5,0,3.4,"trim")
            hall_box(35,9.08,45.35,22,2.85,3.4,"trim")
            # Close the apron above the lower throat so the surface roof has
            # no view back up the stairs past the tunnel ceiling.
            hall_box(34.65,21.75,45.35,22.25,-.58,3.4,"steel")
            arena.stairs((40*side,22*lane),(0,-lane),10,10,base=-3,key="steel")

            # Alternating turns cut any diagonal line through both thresholds.
            for x, start, stop in ((32,22,27.2), (24,26.8,32)):
                hall_box(x-.25,start,x+.25,stop,-3,-.55,"steel")
                arena.chart_walls.append(((x*side,start*lane),(x*side,stop*lane)))

    for side, key in ((-1, "red"), (1, "blue")):
        arena.seats(key, 39*side, 0, 0 if side<0 else math.pi)
        arena.shelter(39*side, 0, side, key)
        arena.partition("y",31*side,-18,18,5.1,((-11,-7.6),(7.6,11)),key)
        arena.partition("y",27*side,-15,15,3.85,((-5,5),),"steel")

        # Two loading sheds frame the yard, with the pad trajectories kept open.
        x = 13*side
        y = 13*side
        arena.partition("x",y-2.7,x-6,x+6,3.75,((x-2.4,x+2.4),),"trim")
        arena.partition("x",y+3.4,x-6,x+6,3.75,((x-1.9,x+1.9),),"steel")
        arena.box("glass",(x-6.4,y-3.05,3.63),(x+6.4,y+3.7,4.05))
        arena.rack((x-6.2,y-2.3,x-4,y+2.9),"paper",height=2.8)
        arena.jump_pad(19*side,0,0,(3.8*side,0,10.8))

    # The overhead signal box has open landing ends and separate drop points.
    # Other roofs in the yard are below the reach needed to jump onto it.
    arena.deck((-8.4,-5.7,8.4,5.7),10.8,"accent")
    for x in (-6.6,6.6):
        for y in (-4.7,4.7):
            arena.block((x-.8,y-.8,x+.8,y+.8),10.2,"steel")
            for z in (2.6,5.2,7.8):
                arena.box("hazard",(x-.86,y-.88,z),(x+.86,y+.88,z+.28))
    for y in (-5.52,5.52):
        arena.railing((-8.2,y),(-1.6,y),10.8)
        arena.railing((1.6,y),(8.2,y),10.8)
    arena.box("trim",(-4.5,-2.8,14.0),(4.5,2.8,14.42))
    for x in (-4.25,4.25):
        for y in (-2.55,2.55):
            arena.box("steel",(x-.22,y-.22,10.8),(x+.22,y+.22,14.0))
    arena.scanner = [0,0,10.8]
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
    arena.deck((-14, -2.6, 14, 2.6), 5.4, "accent")
    for x in (-11.8, 11.8):
        arena.deck((x-2.2,-5.1,x+2.2,5.1), 5.4, "paper")
        for y in (-4.8, 4.8):
            arena.box("trim", (x-2.2,y-.22,5.4), (x+2.2,y+.22,7.8))
        arena.box("paper", (x-2.2,-5.1,7.7), (x+2.2,5.1,8.1))
    for side in (-1, 1):
        for lo, hi in ((-11.8, -3.2), (3.2, 11.8)):
            arena.railing((lo,2.5*side),(hi,2.5*side),5.4)
        arena.stairs((2*side, 21.5*side), (0,-1.05*side), 1.9, 18)
    arena.scanner = [0, 0, 5.4]

    # Lower reading rooms on both sides of the S-aisle open into the return lane.
    for side in (-1, 1):
        y0, y1 = sorted((12.2*side, 19.5*side))
        for x in (-5.6, 5.6):
            arena.partition("y", x, y0, y1, 5.6, ((y0+2,y1-2),), "trim")
        arena.box("paper", (-5.95,y0,7.15), (5.95,y1,7.58))
        arena.box("steel", (-5.65,y0,5.3), (-5.30,y1,7.15))
        arena.box("steel", (5.30,y0,5.3), (5.65,y1,7.15))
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
    # The cable trench is a real lower floor. Its stairs rejoin the open bench.
    floor_parts = [rect_poly(-45, -27, 45, -23), rect_poly(-45, -18, 45, 27),
                   rect_poly(-45, -23, -30, -18), rect_poly(30, -23, 45, -18),
                   rect_poly(-30, -23, 30, -18)]
    arena.build_surface_poly("floor", floor_parts, [0, 0, 0, 0, -2.4])
    arena.edge(rect_poly(*bounds), 5)
    for y in (-23, -18):
        a, b = (-30, y), (30, y)
        face = [(*a,-2.4), (*b,-2.4), (*b,0), (*a,0)]
        arena.quad("steel", face)
        arena.quad("steel", face[::-1])
    for side in (-1, 1):
        arena.stairs((22*side, -20.5), (side, 0), 5, 8, base=-2.4, key="steel")
    arena.deck((-10,-23,10,-18),0,"rubber")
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
    # A separate calibration room has an upper shelving deck well away from
    # the launch arc. The scanner tower has no connection to this level.
    arena.deck((-10, 15.5, 10, 25.3), 3.6, "steel")
    arena.partition("x", 15.7, -10, 10, 3, ((-7,-3),(-1.4,1.4),(2.5,6.5)), "trim")
    arena.partition("x", 25.1, -10, 10, 3, ((-3.5,3.5),), "steel")
    arena.railing((-9.7,25.1),(9.7,25.1),3.6)
    arena.railing((-9.7,15.7),(9.7,15.7),3.6)
    for side in (-1, 1):
        arena.stairs((23.2*side, 21.5), (-1.1*side,0), 3.6, 12, key="steel")
    arena.scanner = [0, 1, 12]
    return arena


if __name__ == "__main__":
    for create in (printing, records, station, bindery, radio):
        create().export()
