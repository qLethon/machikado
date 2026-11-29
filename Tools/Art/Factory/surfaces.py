"""Paint the model kit's enamel, sheet metal, workshop glazing and floor graphics."""
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


COLORS = {
    "chalk": "#e8ddba", "ink": "#293b43", "steel": "#74848a", "amber": "#ebb64f",
    "teal": "#43999a", "clay": "#b7614c", "piston": "#b7d6d6", "brick": "#b58266",
    "window": "#6ca7ae", "roof": "#698687", "shutter": "#849393", "stripes": "#e4b654",
    "teal_bin": "#3e969c", "clay_bin": "#bb6653", "cream_bin": "#c9ab71", "door": "#465e66",
    "factory_sign": "#223c43", "foundry_sign": "#24474c", "red_gate": "#a85243", "blue_gate": "#397f89",
    "gauge": "#dfd6b6", "grate": "#4b6264", "bolt": "#b1bdb5", "rubber": "#36444a",
}
CELL = (512, 256)
SIZE = (2048, 1536)
FONT = Path(__file__).resolve().parents[3] / "Content/District/room-font.ttf"


def lettering(draw, at, value, size, color, anchor="mm"):
    draw.text(at, value, font=ImageFont.truetype(str(FONT), size), fill=color, anchor=anchor,
              stroke_width=0)


class Finishes:
    def __init__(self):
        self.image = Image.new("RGB", SIZE)
        self.tiles = {}
        for i, (key, color) in enumerate(COLORS.items()):
            x, y = (i % 4) * CELL[0], (i // 4) * CELL[1]
            self.tiles[key] = (x, y)
            tile = Image.new("RGB", CELL, color)
            d = ImageDraw.Draw(tile)
            if key in ("teal_bin", "clay_bin", "cream_bin", "roof"):
                # Inset ribs are stamped into each pressed panel.
                dark = tuple(round(v * .80) for v in tile.getpixel((0, 0)))
                light = tuple(min(255, round(v * 1.14)) for v in tile.getpixel((0, 0)))
                d.rounded_rectangle((12, 12, 499, 243), radius=8, outline=dark, width=5)
                for k in range(28, 481, 29):
                    d.rounded_rectangle((k, 24, k + 12, 230), radius=5, fill=dark)
                    d.line((k + 12, 30, k + 12, 226), fill=light, width=3)
                for k in (18, 494):
                    for h in (17, 238):
                        d.ellipse((k-3,h-3,k+3,h+3),fill="#d9cfad")
            elif key == "window":
                for ix in range(5):
                    for iy in range(2):
                        x0, y0 = 5 + ix * 101, 5 + iy * 126
                        d.rectangle((x0,y0,x0+96,y0+120),fill=("#8cbac0","#609298","#7da9b0")[(ix+2*iy)%3])
                        d.polygon([(x0+5,y0+5),(x0+49,y0+5),(x0+23,y0+114),(x0+5,y0+114)],
                                  fill="#a0c6c5")
                        d.rectangle((x0,y0,x0+96,y0+120),outline="#425a60",width=6)
                        d.line((x0+7,y0+7,x0+89,y0+7),fill="#c3d6cc",width=3)
            elif key == "brick":
                for row in range(8):
                    d.line((0,row*32,512,row*32),fill="#dbc1a4",width=3)
                    for x0 in range(-64+(row%2)*46,514,92):
                        d.line((x0,row*32,x0,(row+1)*32),fill="#dbc1a4",width=3)
            elif key in ("grate","shutter"):
                for y0 in range(7,250,14):
                    d.line((0,y0,512,y0),fill="#344b54",width=4)
                    d.line((0,y0+4,512,y0+4),fill="#a5b0aa",width=2)
            elif key == "stripes":
                for x0 in range(-200,620,100):
                    d.polygon([(x0,0),(x0+42,0),(x0+170,256),(x0+128,256)],fill="#3e4745")
            elif key == "door":
                d.rounded_rectangle((75,10,439,247),radius=12,outline="#a5b6a7",width=5)
                d.rounded_rectangle((154,45,358,123),radius=9,fill="#262f32",outline="#ccbc9c",width=4)
                d.line((330,165,379,165),fill="#e1d7b8",width=6)
            elif key in ("factory_sign","foundry_sign","red_gate","blue_gate"):
                d.rounded_rectangle((8,8,503,247),radius=18,outline="#e8e0c6",width=5)
                name, sub = {"factory_sign":("CAST","MINIATURE WORKS"), "foundry_sign":("FOUNDRY","MOLDING  DEPT."),
                             "red_gate":("01","VERMILION"), "blue_gate":("02","TURQUOISE")}[key]
                lettering(d,(256,109),name,87,"#f3e9cb")
                d.line((69,176,443,176), fill="#eabc70",width=3)
                lettering(d,(256,207),sub,26,"#e7dab8")
            elif key == "gauge":
                d.ellipse((138,9,374,246),fill="#31444a")
                d.ellipse((150,21,362,233),fill="#eee2b9")
                for angle in np.linspace(205,335,9):
                    v=np.array([np.cos(np.deg2rad(angle)),np.sin(np.deg2rad(angle))])
                    d.line([tuple((256,139)+v*80),tuple((256,139)+v*95)],fill="#34474c",width=3)
                d.line((256,139,307,83), fill="#a64e42",width=6)
                lettering(d,(256,184),"PRESS",17,"#34474c")
            # Microscopic variation stays within each tile to keep the painted kit readable at distance.
            rgb=np.asarray(tile,dtype=np.float32)
            rng=np.random.default_rng(3155+i)
            rgb+=rng.normal(0,1.4,(*rgb.shape[:2],1))
            self.image.paste(Image.fromarray(np.clip(rgb,0,255).astype("uint8")),(x,y))

    def uv(self, key, coords):
        # Inset to prevent adjacent paint samples from bleeding at UV boundaries.
        x,y=self.tiles[key]
        return (np.asarray(coords)*(np.array(CELL)-8)+(x+4,y+4))/SIZE


def paint_floor():
    width,height=3072,2048
    scale=32
    rng=np.random.default_rng(12640)
    noise=rng.normal(0,2.6,(height,width)).astype(np.float32)
    for size,weight in [((32,24),5.),((128,85),2.)]:
        low=rng.normal(128,22,size[::-1]).clip(0,255).astype("uint8")
        noise+=(np.asarray(Image.fromarray(low).resize((width,height),Image.Resampling.BICUBIC),
                          dtype=np.float32)-128)*weight/22.
    image=Image.fromarray(np.clip(noise[:,:,None]+[143,150,142],0,255).astype("uint8"))
    d=ImageDraw.Draw(image)
    def point(x,y):
        return round((x+48)*scale),round((32-y)*scale)
    def segment(a,b,color,width_m):
        d.line([point(*a),point(*b)],fill=color,width=max(1,round(width_m*scale)))
    for x in range(-48,49,4):
        segment((x,-32),(x,32),"#747e79",.046)
    for y in range(-32,33,4):
        segment((-48,y),(48,y),"#747e79",.046)
    for s in (-1,1):
        side="#a56353" if s<0 else "#428a8c"
        # Twin loading apron, hatch marks and the inlaid gate numerals.
        for y in (-11,11):
            segment((s*46,y),(s*33,y),"#e5cd87",.15)
        for y in range(-10,11,2):
            segment((s*33,y),(s*33,y+1.25),side,.25)
        for y in (-22,-12,6,26):
            segment((s*30,y),(s*10,y),"#e8debb",.14)
        for x in range(10,31,2):
            segment((s*x,-22),(s*(x+1.2),-20.8),"#dbc285",.13)
        for x in range(3,45,4):
            segment((s*x,0),(s*(x+1.7),0),"#ddd6b8",.12)
        for y in (-27,28):
            for x in range(0,46,3):
                segment((s*x,y),(s*(x+2.05),y),"#e2bb71",.20)
        d.rounded_rectangle([point(min(s*44,s*40),2.4),point(max(s*44,s*40),-2.4)],radius=15,
                            fill=side,outline="#ded8bc",width=4)
        lettering(d,point(s*42,0),"01" if s<0 else "02",74,"#f0e2bd")
    cx,cy=point(0,0)
    for rad,color,thick in [(5.4,"#eee0b4",.16),(4.9,"#425c60",.17)]:
        r=rad*scale
        d.ellipse((cx-r,cy-r,cx+r,cy+r),outline=color,width=round(thick*scale))
    for p in range(8):
        angle=p*np.pi/4
        direction=np.array([np.cos(angle),np.sin(angle)])
        segment(direction*4.25,direction*4.66,"#f3dfac",.20)
    lettering(d,(cx,cy),"CAST",54,"#f3dfac")
    return image
