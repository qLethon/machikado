"""Build Mapwar's hand-mounted arcade props. Design coordinates are centimetres."""
# /// script
# dependencies = ["numpy", "pillow", "scipy"]
# ///
import argparse
from math import cos, sin, tau
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from build_runner import ART, Model

NAMES = ("Spade", "MachineGun", "Shotgun", "Rifle", "Gatling", "Bazooka", "Grenade")
LABELS = ("PETAL", "SKIP", "POP DUO", "COMET", "CAROUSEL", "SODA JET", "ZAP")
PAINT = dict(ink="#252338", navy="#454158", edge="#696279", plum="#88476b", red="#fa6678",
             pale="#fff1ce", yellow="#ffbe48", lime="#b7e45b", green="#699e52", teal="#47cec6",
             blue="#528bbd", steel="#a7b8c7", dark="#131829", white="#f7fcf0")

def paint_sheet():
    atlas = Image.new("RGB", (512, 512), PAINT["ink"])
    draw = ImageDraw.Draw(atlas)
    coords = {}
    for i, (name, color) in enumerate(PAINT.items()):
        x, y = (i % 8)*64, (i//8)*48
        draw.rectangle((x,y,x+63,y+47), fill=color)
        coords[name] = ((x+32)/512,(y+24)/512)
    font_file = Path("C:/Windows/Fonts/arialbd.ttf")
    font = ImageFont.truetype(str(font_file), 30) if font_file.exists() else ImageFont.load_default(size=30)
    for i, label in enumerate(LABELS):
        y = 104+56*i
        draw.rounded_rectangle((3,y,508,y+48), radius=12, fill=PAINT["navy"], outline=PAINT["steel"], width=3)
        draw.polygon([(14,y+24),(25,y+8),(38,y+24),(25,y+40)], fill=PAINT["yellow"])
        draw.text((48,y+5), f"MW / {label}", fill=PAINT["white"], font=font)
        draw.text((422,y+5), f"{i+1:02}", fill=PAINT["lime"], font=font)
        for k in range(3):
            x=364+14*k
            draw.polygon([(x,y+35),(x+9,y+13),(x+14,y+13),(x+5,y+35)],fill=PAINT["teal"])
    return atlas, coords

class Prop:
    def __init__(self, slot):
        self.slot = slot
        self.m = Model()
        self.m.image, self.m.palette = paint_sheet()
        self.m.uv_size = self.m.image.size
        self.m.bone("Grip", None, (0,0,0))
        self.weight = {"Grip":1}
    def vertex(self, p, color):
        return self.m.vertex(np.asarray(p)*.01, self.m.palette[color] if isinstance(color,str) else color, self.weight)
    def face(self, points, color, outward):
        p=np.array(points)
        order=list(range(len(p)))
        if np.dot(np.cross(p[1]-p[0],p[2]-p[0]),outward)<0:
            order.reverse()
        ids=[self.vertex(p[k],color if isinstance(color,str) else color[k]) for k in order]
        for k in range(1,len(ids)-1):
            self.m.faces.append((ids[0],ids[k],ids[k+1]))
    def plate(self, outline, width, color, x=0, bevel=.65):
        # Outline vertices run around a convex profile in the longitudinal/vertical plane.
        points=np.array(outline,dtype=float)
        center=points.mean(axis=0)
        inset=np.maximum(.68,1-bevel/np.maximum(np.ptp(points,axis=0)*.5,.1))
        inner=center+(points-center)*inset
        rings=[np.array([[xx,y,z] for z,y in line]) for xx,line in
               ((x-width,inner),(x-width+min(bevel,width*.5),points),
                (x+width-min(bevel,width*.5),points),(x+width,inner))]
        self.face(rings[0],color,[-1,0,0])
        self.face(rings[-1],color,[1,0,0])
        for a,b in zip(rings,rings[1:]):
            for i in range(len(a)):
                j=(i+1)%len(a)
                quad=[a[i],a[j],b[j],b[i]]
                self.face(quad,color,np.mean(quad,axis=0)-[x,center[1],center[0]])
    def box(self, back, front, low, high, width, color, x=0, corner=1):
        c=min(corner,(front-back)*.25,(high-low)*.3)
        self.plate([(back+c,low),(front-c,low),(front,low+c),(front,high-c),(front-c,high),
                    (back+c,high),(back,high-c),(back,low+c)],width,color,x,min(.65,c*.6))
    def lathe(self, rings, color, x=0,y=0,z=0,axis="forward",sides=24):
        # Cross sections may fold back inside the front lip to form a recessed face.
        centers=[np.array([x,y,z])+np.array((0,0,d) if axis=="forward" else (d,0,0)) for d,a,b in rings]
        self.m.tube([p*.01 for p in centers],[a*.01 for d,a,b in rings],[b*.01 for d,a,b in rings],
                    color,next(iter(self.weight)),axis,sides)
    def collar(self, back, front, r, color, y=0,x=0, ratio=1):
        t=min((front-back)*.22,.5)
        self.lathe([(back,r*.93,r*ratio*.93),(back+t,r,r*ratio),(front-t,r,r*ratio),(front,r*.93,r*ratio*.93)],color,x,y)
    def nozzle(self, end, r, color, y=0,x=0):
        self.lathe([(end-4,r*.93,r*.93),(end-3,r,r),(end-.5,r,r),(end,r*.94,r*.94),
                    (end,r*.74,r*.74),(end-2.7,r*.67,r*.67)],color,x,y)
        self.collar(end-3,end-2.6,r*.66,"dark",y,x)
        self.collar(end-2.65,end-2.5,r*.36,"teal",y,x)
    def dial(self, z,y,width,r,color):
        for sign in (-1,1):
            x=sign*width
            for inset,rad,c in ((0,r,"ink"),(.4,r*.84,color),(.75,r*.50,"pale"),(.95,r*.28,"navy")):
                a=x+sign*inset; b=a+sign*.45
                self.lathe([(min(a,b),rad*.95,rad*.95),(max(a,b),rad,rad)],c,y=y,z=z,axis="lateral",sides=12)
    def badge(self, back,front,y,h,width):
        v=(104+56*self.slot)/512
        for sign in (-1,1):
            points=[[sign*width,y-h,back],[sign*width,y-h,front],[sign*width,y+h,front],[sign*width,y+h,back]]
            u1,u2=(.011,.99) if sign<0 else (.99,.011)
            self.face(points,[(u1,v+.09),(u2,v+.09),(u2,v),(u1,v)],[sign,0,0])
    def chevrons(self,start,y,width,color,number=3):
        for side in (-1,1):
            for j in range(number):
                z=start+2.7*j
                self.plate([(z,y-1.3),(z+1.1,y-1.3),(z+2.3,y+1.3),(z+1.1,y+1.3)],
                           .14,color,side*width,bevel=.12)
    def lamp(self,back,front,base,width,paint):
        self.box(back,front,base,base+1.3,width,"ink",corner=.8)
        self.box(back+.7,front-.7,base+1.1,base+1.85,width*.68,paint,corner=.6)
    def side_emblem(self,z,y,width,base,center):
        for sign in (-1,1):
            for offset,size,color in ((0,2.5,base),(.2,1.6,"pale"),(.4,.8,center)):
                self.plate([(z-size,y),(z,y+size),(z+size,y),(z,y-size)],.20,color,sign*(width+offset),bevel=.12)
    def handle(self):
        self.plate([(-8,-12),(-2,-13),(3,1),(1,5),(-4,4)],2.9,"navy")
        for i in range(3):
            self.box(-6.4+i*.65,-2.2+i*.65,-10+i*2.3,-9+i*2.3,3,"edge",corner=.25)
    def stock(self, back, top, paint):
        self.plate([(back,-4),(back+3,-6),(-5,1),(2,top-1),(-5,top),(back+3,top)],3.8,paint)
        self.box(back-1,back+2,-5,top+.3,4,"ink")
        self.plate([(back+4,top-3),(back+13,top-3),(back+17,top-1),(back+4,top-1)],3.85,"steel",bevel=.2)
    def vents(self,start,y,count,width):
        for i in range(count):
            z=start+3.2*i
            for sign in (-1,1):
                self.plate([(z,y),(z+1.35,y),(z+2.7,y+3),(z+1.3,y+3)],.2,"ink",sign*width,bevel=.13)

def red_pencil(p):
    # The two grips lie on the same axis, at -6 and +9.2 cm from the hand mount.
    colors = dict(lacquer="#e63041", cherry="#b82239", scarlet="#fa414d",
                  cedar="#edb47e", sapwood="#f7ce97", grain="#da9c69",
                  core="#b91c36", foil="#f8d28b")
    sheet = ImageDraw.Draw(p.m.image)
    for i, (name, color) in enumerate(colors.items()):
        x = i*64
        sheet.rectangle((x,492,x+63,511), fill=color)
        p.m.palette[name] = ((x+32)/512,502/512)
    # The first prop owns the common atlas. The existing six other label rows
    # keep their original pixels and UVs.
    sheet.rectangle((0,102,511,154), fill=colors["lacquer"])
    font_path = Path("C:/Windows/Fonts/arialbd.ttf")
    font = ImageFont.truetype(str(font_path),23) if font_path.exists() else ImageFont.load_default(size=23)
    sheet.text((260,127),"MAPWAR",anchor="lm",font=font,fill=colors["foil"])
    sheet.polygon([(249,122),(253,127),(249,132),(245,127)],fill=colors["foil"])
    sheet.text((392,127),"01",anchor="lm",font=font,fill=colors["foil"])
    corners = np.array([[cos(tau*i/6),sin(tau*i/6)] for i in range(6)])
    def point(xy, radius, z):
        return [*(xy*radius),z]

    core_rim = []
    for i, a in enumerate(corners):
        b = corners[(i+1)%6]
        middle = (a+b)/2
        outward = [*middle,0]
        paint = ("lacquer","cherry","lacquer","scarlet","lacquer","cherry")[i]
        # Lacquered heel and two narrow foil bands wrap all six flats.
        heel = [(-21.5,1.84),(-21.15,2.15),(-18.2,2.15),(-17.8,2.15),
                (-17.05,2.15),(-16.85,2.15)]
        for ((z,r),(end_z,end_r)),color in zip(zip(heel,heel[1:]),[paint,paint,"foil",paint,"foil"]):
            p.face([point(a,r,z),point(b,r,z),point(b,end_r,end_z),point(a,end_r,end_z)],color,outward)
        # A conical cut through a hexagonal flat leaves a curved lacquer edge.
        # The wax core itself is round.
        profile=[]
        for t in np.linspace(0,1,7):
            v=(1-t)*a+t*b
            radius=np.linalg.norm(v)
            profile.append((v,v/radius,56.3-16.6*radius,t))
        for (v,v_unit,z,t),(w,w_unit,end_z,u) in zip(profile,profile[1:]):
            points=[point(v,2.15,-16.85),point(w,2.15,-16.85),point(w,2.15,end_z),point(v,2.15,z)]
            uv=[((5+(q+16.85)*8.35)/512,(106+k*42)/512)
                for q,k in [(-16.85,t),(-16.85,u),(end_z,u),(z,t)]]
            p.face(points,uv if i%2==0 else paint,outward)
            p.face([points[3],points[2],point(w_unit,.66,50.7),point(v_unit,.66,50.7)],
                   ("cedar","sapwood","cedar","grain","sapwood","cedar")[i],outward)
            p.face([point(v_unit,.66,50.7),point(w_unit,.66,50.7),point(w_unit,.11,53.9),point(v_unit,.11,53.9)],"core",outward)
            core_rim.append(point(v_unit,.11,53.9))
    p.face([point(v,1.84,-21.5) for v in corners],"cherry",[0,0,-1])
    p.face(core_rim,"core",[0,0,1])
    return (0,0,53.9)

def pencil_icon():
    path = ART.parent/"weapon-icons.png"
    with Image.open(path) as original:
        atlas = original.convert("RGBA")
    width, height = atlas.width//8, atlas.height
    mask = Image.new("L",(width*4,height*4))
    pen = ImageDraw.Draw(mask)
    def polygon(points,ink):
        pen.polygon([(x*4,y*4) for x,y in points],fill=ink)
    polygon([(12,48),(91,9),(116,4),(99,22),(19,62),(13,60),(10,54)],255)
    polygon([(88,10),(94,11),(94,15),(99,19),(97,23),(92,18),(91,14),(86,13)],0)
    polygon([(102,8),(106,12),(105,14),(100,9)],0)
    polygon([(19,45),(26,58),(23,60),(16,47)],0)
    tile = Image.new("RGBA",(width,height),"white")
    tile.putalpha(mask.resize(tile.size,Image.Resampling.LANCZOS))
    atlas.paste(tile,(0,0))
    atlas.save(path,optimize=True)

def build(slot):
    p=Prop(slot)
    name=NAMES[slot]
    if name=="Spade":
        tip=red_pencil(p)
        pencil_icon()
    else:
        p.handle()
        if name=="MachineGun":
            p.stock(-18,7,"plum")
            p.plate([(-6,0),(13,-1),(23,4),(24,10),(-5,10)],4.1,"teal")
            p.box(-6,15,1,8,4.25,"navy");p.badge(-5,12,5,1.35,4.26)
            p.plate([(6,-12),(12,-13),(15,0),(8,1)],3,"plum")
            p.collar(17,32,3.5,"edge",6);p.nozzle(36,4.4,"yellow",6)
            p.vents(14,5,3,4);p.dial(-3,1.9,4.3,1.2,"red");tip=(0,6,36)
        elif name=="Shotgun":
            p.stock(-25,7,"red")
            p.box(-9,17,-1,9,5.1,"navy");p.badge(-8,10,5,1.5,5.11)
            for x in (-2.8,2.8):
                p.collar(10,39,2.8,"steel",6,x);p.nozzle(42,3.05,"plum",6,x)
            p.box(12,32,-2.5,3.8,5.5,"yellow",corner=2)
            for z in range(15,31,4):p.box(z,z+.85,-2.1,3.1,5.56,"plum",corner=.3)
            p.dial(-4,1.4,5.1,1.45,"yellow");tip=(0,6,42)
        elif name=="Rifle":
            p.stock(-32,8,"pale")
            p.plate([(-11,1),(12,-1),(34,3),(37,7),(31,9),(-10,9)],3.9,"blue")
            p.badge(-9,13,5,1.5,3.91);p.vents(19,4,4,3.89)
            p.collar(29,60,1.7,"steel",6);p.collar(40,43,2.2,"navy",6)
            p.nozzle(65,3.1,"teal",6)
            for z in (-4,9):p.box(z,z+3,8,13,2.25,"ink")
            p.lathe([(-12,3.5,3.5),(-9,3.6,3.6),(-5,2.3,2.3),(10,2.3,2.3),(15,4,4),(19,4,4)],"navy",y=14)
            p.collar(18.6,19.5,3.4,"teal",14);p.dial(4,13.8,2.5,2.3,"yellow");tip=(0,6,65)
        elif name=="Gatling":
            p.box(-30,9,-4,10,7.7,"navy",corner=3)
            p.plate([(-26,4),(-21,-1),(4,0),(9,6),(6,10),(-21,11)],8,"yellow")
            p.badge(-23,-4,6,1.5,8.01);p.vents(-4,4,3,8.05)
            p.collar(-25,1,7.9,"edge",-5);p.collar(-24,-21,8.15,"red",-5)
            p.collar(4,13,8.5,"plum");p.dial(0,1,8.05,2.6,"red")
            p.m.bone("Rotor","Grip",(0,0,0));p.weight={"Rotor":1}
            for k in range(6):
                x,y=5.4*cos(tau*k/6),5.4*sin(tau*k/6)
                p.collar(10,50,2.35,"steel",y,x);p.nozzle(54,2.55,"ink",y,x)
            for z in (15,40):
                p.collar(z,z+3.3,8.45,"navy");p.collar(z+1,z+2,8.6,"yellow")
            tip=(0,0,54)
        elif name=="Bazooka":
            p.lathe([(-36,6,6),(-32,8,8),(-19,7.7,7.7),(-15,6.4,6.4),(6,6.4,6.4),
                     (15,8.6,8.6),(44,10,10),(50,10,10)],"green",y=6)
            for z,r in ((-33,8.3),(-18,8),(10,8),(38,10.3)):p.collar(z,z+2,r,"navy",6)
            p.box(-12,17,2,12,7.2,"navy",corner=2);p.badge(-11,12,7.5,1.7,7.21)
            p.box(-9,2,12,16,3,"yellow");p.dial(8,4,7.25,2.3,"red")
            p.collar(43,53,10.8,"lime",6);p.nozzle(58,11.2,"yellow",6)
            for sign in (-1,1):p.box(19,35,5,10,1.2,"lime",sign*8.9)
            tip=(0,6,58)
        else:
            p.stock(-22,7,"plum")
            p.box(-10,30,0,11,6,"navy",corner=3)
            p.lathe([(-1,6.6,6.6),(2,9,9),(19,9,9),(23,6.9,6.9)],"plum",y=-1)
            for k in range(8):
                x,y=7.65*cos(tau*k/8),-1+7.65*sin(tau*k/8)
                p.collar(2,19,1.9,"red",y,x)
            p.collar(1,4,9.35,"ink",-1);p.collar(17,20,9.35,"green",-1)
            p.collar(23,42,6,"green",6);p.nozzle(47,7.45,"lime",6)
            p.box(-9,23,3,12,6.45,"green",corner=2);p.badge(-6,13,8.6,1.5,6.46)
            p.dial(18,7.2,6.5,3,"red")
            p.box(-2,8,12,15,2,"yellow");tip=(0,6,47)
    if name=="MachineGun":
        p.lamp(-2,7,9.9,1.8,"teal");p.chevrons(6.6,-7.2,3,"yellow",2)
        p.side_emblem(-13,1.8,3.78,"navy","teal")
        p.collar(26,27.1,3.65,"yellow",6)
    elif name=="Shotgun":
        p.lamp(4,12,8.9,1.4,"teal");p.side_emblem(-18,1.4,3.8,"plum","yellow")
        for x in (-2.8,2.8):p.collar(34,35.6,2.91,"red",6,x)
    elif name=="Rifle":
        p.side_emblem(-23,2,3.8,"blue","teal");p.lamp(14,19,8.3,1.3,"yellow")
        p.collar(48,49.7,1.85,"yellow",6);p.collar(51,52,1.85,"navy",6)
        p.dial(-3,2.7,3.9,1.15,"teal")
    elif name=="Gatling":
        p.weight={"Grip":1}
        # The bridge has open air under it and two separately moulded feet.
        for z in (-21,-5):p.box(z,z+3.4,9,16.8,2.2,"navy")
        p.box(-22,0,15,18.5,2.7,"teal");p.lamp(-15,-5,18.45,1.35,"pale")
        p.chevrons(-15,-7.1,7.9,"yellow");p.dial(-19,-4.2,7.95,1.7,"yellow")
    elif name=="Bazooka":
        p.lamp(-8,.5,15.8,1.8,"teal");p.chevrons(22,7,10.13,"pale",4)
        for z in (-29,-25):p.collar(z,z+1,8.1,"green",6)
        p.side_emblem(-22,6,7.8,"ink","yellow")
        for k in range(10):
            a=tau*k/10
            p.collar(46,50,.72,"pale",6+10.6*sin(a),10.6*cos(a))
    elif name=="Grenade":
        p.lamp(-2,8,14.8,1.4,"teal");p.side_emblem(-16,1.3,3.8,"navy","red")
        p.collar(27,28.7,6.25,"ink",6);p.collar(31,32,6.22,"lime",6)
        p.chevrons(-4,3.6,6.45,"yellow",2)
        for k in range(8):
            a=tau*k/8
            p.collar(8,12,.98,"pale",-1+8.73*sin(a),8.73*cos(a))
    p.m.bone("Pulse","Grip",np.array(tip)*.01)
    p.m.export("toy-"+name.lower())

if __name__=="__main__":
    from toy_armory_variants import MODELS

    parser = argparse.ArgumentParser(description=__doc__)
    targets = parser.add_mutually_exclusive_group()
    targets.add_argument("--variants-only", action="store_true", help="write only the sixteen shop models")
    targets.add_argument("--starters-only", action="store_true", help="write only the seven starter models")
    args = parser.parse_args()
    if not args.variants_only:
        for slot in range(len(NAMES)):
            build(slot)
    if not args.starters_only:
        for (weapon, variant), design in MODELS.items():
            prop = Prop(NAMES.index(weapon))
            prop.handle()
            tip = design(prop)
            prop.m.bone("Pulse", "Grip", np.asarray(tip)*.01)
            prop.m.export(f"toy-{weapon.lower()}-{variant}")
