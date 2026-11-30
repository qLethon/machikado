"""Original stonework, planting and metalwork for the palace water garden."""

from math import cos, pi, sin

import numpy as np
from PIL import Image, ImageDraw


COLORS = {
    "limestone": "#cabca3", "marble": "#e4d9be", "paving": "#bdb5a3",
    "gravel": "#cdba94", "grass": "#66844b", "hedge": "#466944",
    "cypress": "#365c4c", "trunk": "#685540", "roses": "#865c60",
    "lavender": "#847c99", "bronze": "#525752", "gilt": "#aa874c",
    "copper": "#63877b", "azure": "#49788b", "blush": "#ac676a",
    "waterbed": "#658f85", "spray": "#b1dedb", "window": "#809fa4",
    "sun": "#ad6a66", "shell": "#527d8a",
}
CELL = 512
PAD = 8
N = CELL - 2 * PAD
Y, X = np.mgrid[0:N, 0:N].astype(np.float32) / N


def rgb(hex_color):
    return tuple(bytes.fromhex(hex_color.lstrip("#")))


def tone(base, delta):
    return tuple(max(0, min(255, round(c + delta))) for c in base)


def field(rng, cols, rows):
    """Periodic interpolated field, continuous across a repeated tile."""
    lattice = rng.normal(128, 24, (rows, cols)).clip(0, 255).astype("uint8")
    border = np.pad(lattice, 2, mode="wrap")
    image = Image.fromarray(border)
    region = (2, 2, 2 + cols, 2 + rows)
    smooth = image.resize((N, N), Image.Resampling.BICUBIC, box=region)
    return (np.asarray(smooth, dtype=np.float32) - 128) / 24


def shaded(image, amount):
    colors = np.asarray(image, dtype=np.float32) + amount[..., None]
    return Image.fromarray(colors.clip(0, 255).astype("uint8"))


def masonry(draw, rng, base, rows, cols):
    """Staggered dressed blocks with recessed mortar and softened bevels."""
    height, width = N / rows, N / cols
    draw.rectangle((0, 0, N, N), fill=tone(base, -29))
    for row in range(rows):
        offset = .5 * (row % 2)
        shades = rng.normal(0, 5, cols)
        for i in range(-1, cols):
            x, y = round((i + offset) * width), round(row * height)
            right, bottom = round((i + 1 + offset) * width), round((row + 1) * height)
            color = tone(base, shades[i % cols])
            draw.rounded_rectangle((x + 1, y + 1, right - 1, bottom - 1), 3, fill=color)
            draw.line((x + 4, y + 2, right - 3, y + 2), fill=tone(color, 10), width=2)
            draw.line((x + 2, y + 4, x + 2, bottom - 4), fill=tone(color, 6))
            draw.line((x + 3, bottom - 2, right - 3, bottom - 2), fill=tone(color, -11))


def sprig(draw, x, y, angle, size, width, color):
    """Paint a tapered, folded leaf viewed obliquely."""
    dx, dy = cos(angle) * size, sin(angle) * size
    nx, ny = -sin(angle) * width, cos(angle) * width
    root, tip = (x - dx, y - dy), (x + dx, y + dy)
    draw.polygon([root, (x + nx, y + ny), tip, (x - nx, y - ny)], fill=color)
    draw.polygon([root, (x + nx, y + ny), tip], fill=tone(color, 7))


def planting(draw, rng, key):
    # Repeat the same plant centres beyond each edge; clipped branches, leaves
    # and flower heads meet their other half on the neighbouring surface.
    conifer = key == "cypress"
    lawn = key == "grass"
    base = rgb({"cypress": "#375547", "grass": "#617b44"}.get(key, "#3e5e3a"))
    count = 2200 if lawn else 1150
    for _ in range(count):
        x, y = rng.uniform(0, N, 2)
        angle = rng.uniform(-pi, pi) if not conifer else rng.uniform(-2.4, -.72)
        length = rng.uniform(5, 14) if not lawn else rng.uniform(3, 8)
        shade = rng.normal(0, 9)
        color = tone(base, shade)
        for ix in ([0, N] if x < 30 else [-N, 0] if x > N - 30 else [0]):
            for iy in ([0, N] if y < 30 else [-N, 0] if y > N - 30 else [0]):
                x0, y0 = x + ix, y + iy
                if lawn:
                    for a in (angle, angle + .38):
                        sprig(draw, x0, y0, a, length, .9, color)
                    continue
                for i in range(3):
                    t = i / 3
                    rootx, rooty = x0 + t * length * cos(angle), y0 + t * length * sin(angle)
                    for side in (-1, 1):
                        direction = angle + side * .78
                        size = (1 - .36 * t) * length * (.48 if conifer else .34)
                        tipx = rootx + size * cos(direction)
                        tipy = rooty + size * sin(direction)
                        sprig(draw, tipx, tipy, direction, size,
                              size * (.22 if conifer else .53), tone(color, 4 * i))


def rose_cluster(draw, x, y, radius, color):
    shadow = tone(color, -35)
    draw.ellipse((x-radius, y-radius, x+radius, y+radius), fill=shadow)
    # Curved petals overlap from the outside towards a tightly rolled centre.
    for ring, petals in ((.78, 5), (.47, 4), (.19, 3)):
        for i in range(petals):
            a = i * 2*pi/petals + 2*ring
            points = []
            for s in np.linspace(-1, 1, 7):
                t = a + s * 2.6 / petals
                r = radius * (ring + .16*(1-s*s))
                points.append((x+r*cos(t), y+r*sin(t)))
            draw.line(points, fill=tone(color, 16*cos(a+2)-9*ring), width=max(2, round(radius*.25)))


def flowering(draw, rng, key):
    for _ in range(82 if key == "roses" else 360):
        x, y = rng.uniform(0, N, 2)
        color = rgb(rng.choice(("#c27384", "#a95770", "#dfa1aa", "#cd788b", "#e5b7a5")
                               if key == "roses" else ("#9889b2", "#ae9dc5", "#7a749d")))
        size = rng.uniform(3.3, 7.5)
        lean = rng.uniform(-.65, .65)
        for dx in ([0,N] if x < 30 else [-N,0] if x > N-30 else [0]):
            for dy in ([0,N] if y < 30 else [-N,0] if y > N-30 else [0]):
                xx, yy = x+dx, y+dy
                if key == "roses":
                    for bx, by, r in ((0, 0, 1), (size, size*1.1, .68), (-size*.8, size, .53)):
                        rose_cluster(draw, xx+bx, yy+by, size*r, color)
                else:
                    draw.line((xx-2*lean, yy+7, xx+lean*size*2, yy-size*2), fill="#738464", width=2)
                    for i in range(5):
                        t, width = i/4, 2.4-.22*i
                        sx = xx+lean*size*t*2+(i%2-.5)*width
                        sy = yy-size*t*2
                        draw.ellipse((sx-width, sy-width, sx+width, sy+width), fill=tone(color, -12+5*i))


def sash(draw):
    draw.rectangle((0, 0, N, N), fill="#bebaa0")
    for row in range(4):
        for col in range(3):
            x = 12 + col*(N-24)/3
            y = 12 + row*(N-24)/4
            w, h = (N-24)/3-5, (N-24)/4-5
            pane = tone((122, 152, 151), 4*col-7*row)
            draw.rectangle((x,y,x+w,y+h), fill=pane)
            draw.polygon([(x+2,y+2),(x+w*.58,y+2),(x+w*.11,y+h-2),(x+2,y+h-2)],
                         fill=tone(pane,8))
            draw.line([(x+w,y),(x,y),(x,y+h)],fill="#536766",width=4)
            draw.line([(x,y+h),(x+w,y+h),(x+w,y)],fill="#d7d1b3",width=2)


def crest(draw, key):
    # Raised bronze sun and scallop distinguish the two garden pavilions.
    dark, gold, light = "#746344", "#cfb575", "#f2d9a1"
    cx, cy = N//2, N//2
    for inset, width, color in ((12, 8, dark),(15, 4, gold),(23, 2, light),(38, 4, gold)):
        draw.rounded_rectangle((inset,inset,N-inset,N-inset),radius=27,outline=color,width=width)
    if key == "sun":
        for i in range(24):
            a = i*pi/12
            radius = 143 if i%2 == 0 else 119
            coords = [(cx+r*cos(t),cy+r*sin(t)) for r,t in ((66,a-.085),(radius,a),(66,a+.085))]
            draw.polygon(coords,fill=gold,outline=dark,width=2)
            draw.line(coords[:2],fill=light,width=2)
        for r,c in ((69,dark),(65,gold),(53,dark),(50,gold)):
            draw.ellipse((cx-r,cy-r,cx+r,cy+r),fill=c)
    else:
        pivot = (cx, cy+90)
        for i in range(11):
            a = (206+i*12.8)*pi/180
            radius = 164 + 32*sin(i*pi/10)
            lip = [(cx+(radius-8*s*s)*cos(a+s*.116),cy+90+(radius-8*s*s)*sin(a+s*.116))
                   for s in (-1,-.55,0,.55,1)]
            draw.polygon([pivot,*lip],fill=tone(rgb(gold),7*cos(a)),outline=dark,width=2)
            draw.line([pivot,lip[2]],fill=light,width=3)
        draw.ellipse((cx-26,cy+80,cx+26,cy+99),fill=gold,outline=dark,width=3)
    for side in (-1,1):
        points=[]
        for i in range(13):
            a = (.09 + i*.047)*pi
            x,y = cx + side*159*cos(a), cy + 155*sin(a)
            points.append((x,y))
            for k in (-1,1):
                sprig(draw,x+side*4,y,a*side+k*.7+pi/2,9,3.2,rgb(gold))
        draw.line(points,fill=gold,width=3)


def material(key, seed):
    rng = np.random.default_rng(seed)
    base = rgb(COLORS[key])
    if key in ("hedge","cypress","roses","lavender"):
        base = rgb("#315135" if key != "cypress" else "#304c40")
    tile = Image.new("RGB", (N,N), base)
    draw = ImageDraw.Draw(tile)
    light = 3*field(rng, 5, 5) + 1.9*field(rng, 28, 28)
    grain = 2
    if key in ("limestone","paving","waterbed"):
        rows,cols = {"limestone":(5,4), "paving":(4,3), "waterbed":(13,12)}[key]
        masonry(draw,rng,base,rows,cols)
        if key == "waterbed":
            light += 2.7*field(rng,3,7)
        else:
            light += 3*field(rng,14,18)
    elif key == "marble":
        bends = X*2 + Y + .23*field(rng,4,4) + .04*field(rng,17,15)
        vein = abs(np.sin(2*pi*bends))
        light -= 12*np.exp(-8*vein)
    elif key == "gravel":
        for _ in range(15000):
            x,y = rng.integers(0,N,2)
            radius = rng.uniform(.45,2.1)
            draw.ellipse((x,y,x+radius*1.6,y+radius),fill=tone(base,rng.normal(0,11)))
    elif key in ("grass","hedge","cypress","roses","lavender"):
        planting(draw,rng,key)
        if key in ("roses","lavender"):
            flowering(draw,rng,key)
        light += 4*field(rng,13,13)
    elif key == "trunk":
        stripe = X*18 + .46*field(rng,18,3)
        light += 4*field(rng,37,4) - 9*np.exp(-5*abs(np.sin(stripe*2*pi)))
    elif key == "copper":
        masonry(draw,rng,base,2,3)
        light += 6*field(rng,12,2)
    elif key == "gilt":
        light += 3*field(rng,9,3)
    elif key in ("azure","blush"):
        masonry(draw,rng,base,8,8)
    elif key == "spray":
        light += 4*field(rng,22,4)
    elif key == "window":
        sash(draw)
    elif key in ("sun","shell"):
        crest(draw,key)
    if key in ("window","spray","bronze","gilt"):
        grain = 1
    return shaded(tile, light + rng.normal(0, grain, (N,N)))


class Finishes:
    def __init__(self):
        self.image = Image.new("RGB", (5*CELL, 4*CELL))
        self.tiles = {}
        for index,key in enumerate(COLORS):
            pos = ((index%5)*CELL, (index//5)*CELL)
            self.tiles[key] = pos
            pixels = np.asarray(material(key, 6318+index))
            gutter = np.pad(pixels, ((PAD,PAD),(PAD,PAD),(0,0)), mode="wrap")
            self.image.paste(Image.fromarray(gutter), pos)

    def uv(self, key, coords):
        return (np.asarray(self.tiles[key]) + PAD + np.asarray(coords)*N) / self.image.size
