# /// script
# dependencies = ["pillow>=11,<13"]
# ///
"""Bake the miniature observatory, its contact geometry and its north-up plans."""
from array import array
from math import cos, sin, pi, hypot, sqrt
from pathlib import Path
import random
import struct

from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parents[1] / "Content/District/NightWorkshop"
TILE, COLS = 512, 6
NAMES = ("oak", "walnut", "blue", "wine", "brass", "paper", "midnight", "cream", "iron", "teal",
         "atlas", "tide", "ember", "pages", "orbit", "stars", "moon", "pad", "clock", "rug",
         "drawer", "blueprint", "window", "lamp", "wall", "lens", "shingles", "gable", "spine", "tin")
atlas = Image.new("RGB", (COLS*TILE, COLS*TILE))
rng = random.Random(227)
GOLD = "#e8c785"


def font(size, serif=False):
    return ImageFont.truetype("times.ttf" if serif else "arial.ttf", size)


def star(d, x, y, r, color):
    d.polygon([(x+r*cos(pi*i/4)*(1 if i%2==0 else .23),
                y+r*sin(pi*i/4)*(1 if i%2==0 else .23)) for i in range(8)], fill=color)


def paint(name):
    colors = ("#a16b4b","#654236","#3a6585","#974f54","#bb904a","#e5d3af","#263749","#ddd3b8",
              "#343f48","#43817f","#243e57","#375e65","#783e4b","#dbc9a5","#244e58",
              "#172943","#182942","#227c84","#e8d9b6","#703e4b","#3e6268","#22405a","#182b4a","#ffe7a4","#454b62",
              "#243549","#45657c","#a47e60","#623e45","#51818a")
    im=Image.new("RGB",(512,512),colors[NAMES.index(name)])
    d=ImageDraw.Draw(im)
    if name in ("oak","walnut"):
        base=im.getpixel((0,0))
        for y in range(512):
            tone=rng.uniform(-7,7)+3*sin(y*.17)
            d.line((0,y,512,y),fill=tuple(round(c+tone) for c in base))
        for _ in range(110):
            x,y=rng.randrange(-150,512),rng.randrange(512)
            d.arc((x,y-4,x+rng.randrange(85,350),y+4),12,163,fill=tuple(c-13 for c in base))
        for y in (1,129,257,385):
            d.line((0,y,511,y),fill="#694632",width=3)
        for x,y in ((94,0),(356,128),(223,256),(440,384)):
            d.line((x,y,x,y+126), fill="#6e4b36",width=2)
        if name=="walnut": im=im.transpose(Image.Transpose.ROTATE_90)
    elif name=="lens":
        for r in range(249,0,-1):
            a=1-r/249
            d.ellipse((256-r,256-r,256+r,256+r), fill=(26+int(15*a),44+int(62*a),65+int(65*a)))
        for r in (245,234,221): d.ellipse((256-r,256-r,256+r,256+r),outline="#799baf",width=3)
        d.polygon(((98,125),(177,65),(274,56),(122,206)),fill="#8ab3c6")
        d.polygon(((110,231),(292,56),(318,61),(112,259)),fill="#60899d")
    elif name=="shingles":
        for row in range(7):
            for col in range(-1,7):
                x=col*96+48*(row%2); y=row*84-34
                d.rounded_rectangle((x,y,x+96,y+92),radius=17,fill=rng.choice(("#426174","#486a7e","#547489")),outline="#314758",width=4)
                d.line((x+11,y+68,x+81,y+68),fill="#70909c",width=2)
    elif name=="gable":
        for x in range(0,512,50):
            d.line((x,0,x,512),fill="#83654f",width=3)
        d.ellipse((191,149,321,279),fill="#293f50",outline=GOLD,width=8)
        star(d,256,214,45,GOLD)
    elif name=="spine":
        for y in (20,40,470,490): d.line((12,y,500,y),fill=GOLD,width=5)
        d.rounded_rectangle((67,87,445,149),12,outline=GOLD,width=4)
        for y in (227,287,347): star(d,256,y,16,GOLD)
    elif name=="tin":
        for y in (37,54,439,461): d.line((0,y,512,y),fill=GOLD,width=5)
        d.ellipse((150,130,362,342),outline="#d6d0ad",width=6)
        star(d,256,234,76,GOLD)
    elif name=="pages":
        for y in range(4,512,5):
            d.line((0,y,511,y+rng.choice((-1,0,1))), fill=rng.choice(("#b4a48b","#c9b79b","#ede2c6")))
    elif name in ("atlas","tide","ember","blueprint","orbit"):
        d.rounded_rectangle((13,13,498,498),12,outline=GOLD,width=4)
        d.rectangle((24,24,487,487),outline=GOLD)
        for x,y in ((40,40),(472,40),(40,472),(472,472)): star(d,x,y,9,GOLD)
        for r in (47,76,99,108):
            d.ellipse((256-r,234-r,256+r,234+r),outline=GOLD,width=2)
        for i in range(48):
            a=i*pi/24
            d.line((256+109*cos(a),234+109*sin(a),256+(118 if i%4==0 else 112)*cos(a),
                    234+(118 if i%4==0 else 112)*sin(a)),fill=GOLD,width=2)
        for a,r in ((.6,76),(3.7,99),(4.9,47)): star(d,256+r*cos(a),234+r*sin(a),12,GOLD)
        star(d,256,234,32,"#fff0bd")
        title={"atlas":"LUNAR ATLAS","tide":"OCEAN TIDES","ember":"SOLAR STUDIES",
               "blueprint":"SKY SURVEY","orbit":"ORRERY"}[name]
        d.text((256,370),title,font=font(41,True),fill=GOLD,anchor="mm")
        d.text((256,425),"NIGHTFALL   /   OBSERVATORY",font=font(14),fill=GOLD,anchor="mm")
    elif name in ("stars","moon","window"):
        for y in range(512): d.line((0,y,512,y),fill=(19+y//19,31+y//15,55+y//11))
        for _ in range(190):
            x,y=rng.randrange(512),rng.randrange(512); r=rng.choices([1,2,4,7],[12,7,3,1])[0]
            star(d,x,y,r,rng.choice(("#b5bad2","#e8d6aa","#819cbb")))
        if name=="moon":
            d.ellipse((135,66,354,285),fill="#e9d9b2")
            for _ in range(38):
                x,y=rng.randint(150,331),rng.randint(80,265); r=rng.randint(3,13)
                if hypot(x-244,y-175)<94: d.ellipse((x-r,y-r,x+r,y+r), fill="#d7cbae")
        for i in range(14):
            x=i*42-18; y=rng.randrange(380,467)
            d.rectangle((x,y,x+42,512), fill="#243149")
            d.polygon(((x-5,y),(x+20,y-20),(x+47,y)),fill="#202b42")
            if i%3: d.rectangle((x+5,y+12,x+12,y+25),fill="#d6ae74")
    elif name=="pad":
        for r,c,w in ((244,"#173d4a",16),(219,GOLD,9),(199,"#8ccac2",3)):
            d.ellipse((256-r,256-r,256+r,256+r),outline=c,width=w)
        for y in (128,216,304):
            d.line([(140,y+61),(256,y),(372,y+61)],fill="#fff0b7",width=19,joint="curve")
    elif name=="clock":
        d.ellipse((15,15,497,497),outline="#6d5031",width=12)
        for i in range(60):
            a=i*pi/30
            r=190 if i%5==0 else 215
            d.line((256+r*sin(a),256-r*cos(a),256+226*sin(a),256-226*cos(a)),fill="#353746",width=6 if i%5==0 else 2)
        d.line((182,133,256,256,362,191),fill="#353746",width=13)
        d.ellipse((242,242,270,270),fill="#ab7846")
    elif name=="rug":
        for i in (10,20,35,46): d.rectangle((i,i,511-i,511-i),outline=GOLD,width=2)
        for x in range(64,495,96):
            for y in range(64,495,96): star(d,x,y,14,"#c89276")
    elif name=="drawer":
        d.rounded_rectangle((12,20,498,489),18,outline="#adc0af",width=5)
        d.rectangle((185,218,327,272),fill="#af9164",outline="#dfcda3",width=4)
        d.rectangle((198,228,314,259),fill="#dfd4bc")
    elif name=="wall":
        for x in range(0,512,64): d.line((x,0,x,511),fill="#505569",width=2)
        for x in range(32,512,64):
            for y in range(32,512,64): star(d,x,y,4,"#666575")
    index=NAMES.index(name)
    atlas.paste(im,((index%COLS)*TILE,(index//COLS)*TILE))


verts=array("f")
obstacles=[]
plan=[]


def quad(points, tile, uv=((0,1),(1,1),(1,0),(0,0))):
    a,b,c=points[:3]
    u=[b[i]-a[i] for i in range(3)]; v=[c[i]-a[i] for i in range(3)]
    n=(u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])
    length=sqrt(sum(t*t for t in n))
    if length<1e-9: return
    n=tuple(t/length for t in n); i=NAMES.index(tile)
    for k in (0,1,2,0,2,3):
        tx,ty=uv[k]
        verts.extend((*points[k],(i%COLS+(.008+.984*tx))/COLS,(i//COLS+(.008+.984*ty))/COLS,*n))


def box(x,y,z,w,d,h,tile,top=None,front=None,chart=None):
    """z is the bottom. Tag ground-level obstructions for the street routing grid."""
    l,r=x-w/2,x+w/2; b,t=y-d/2,y+d/2; a=z+h
    quad(((l,b,z),(r,b,z),(r,b,a),(l,b,a)),front or tile)
    quad(((r,t,z),(l,t,z),(l,t,a),(r,t,a)),front or tile)
    quad(((r,b,z),(r,t,z),(r,t,a),(r,b,a)),tile)
    quad(((l,t,z),(l,b,z),(l,b,a),(l,t,a)),tile)
    quad(((l,b,a),(r,b,a),(r,t,a),(l,t,a)),top or tile)
    quad(((l,t,z),(r,t,z),(r,b,z),(l,b,z)),tile)
    if z<1.56 and a>.1: obstacles.append((l-.55,b-.55,r+.55,t+.55))
    if chart: plan.append((l,b,r,t,chart))


def tube(start,end,r1,r2,side,cap=None,sides=24):
    ax=[b-a for a,b in zip(start,end)]; length=sqrt(sum(t*t for t in ax)); ax=[a/length for a in ax]
    ex=(1,0,0) if abs(ax[2])>.99 else (-ax[1]/hypot(*ax[:2]),ax[0]/hypot(*ax[:2]),0)
    ey=(ax[1]*ex[2]-ax[2]*ex[1],ax[2]*ex[0]-ax[0]*ex[2],ax[0]*ex[1]-ax[1]*ex[0])
    def rim(center,r,i):
        a=2*pi*i/sides
        return tuple(center[k]+r*(ex[k]*cos(a)+ey[k]*sin(a)) for k in range(3))
    for i in range(sides):
        a,b=rim(start,r1,i),rim(start,r1,i+1)
        c,d=rim(end,r2,i+1),rim(end,r2,i)
        quad((a,b,c,d),side)
        def uv(k): return (.5+.5*cos(2*pi*k/sides),.5-.5*sin(2*pi*k/sides))
        quad((end,d,c,c),cap or side,((.5,.5),uv(i),uv(i+1),uv(i+1)))
        quad((start,b,a,a),side)


def book(x,y,z,w,d,h,cover):
    cloth={"ember":"wine","atlas":"blue","tide":"teal"}[cover]
    board=min(.11,h*.14)
    box(x,y,z,w,d,board,cloth)
    box(x,y,z+board,w-.14,d-.17,h-2*board,"pages")
    box(x,y,z+h-board,w,d,board,cloth,top=cover,chart="#a7957b")


def scene():
    # Painted planks, wainscoting and tall sash windows enclose the playable set.
    for x in range(-42,48,12):
        for y in range(-42,48,12):
            quad(((x-6,y-6,0),(x+6,y-6,0),(x+6,y+6,0),(x-6,y+6,0)),"oak")
    for sign in (-1,1):
        box(0,sign*48.6,0,98,1.2,22.8,"wall")
        box(sign*48.6,0,0,1.2,96,22.8,"wall")
        box(0,sign*47.9,0,96,.3,1.1,"walnut")
        box(sign*47.9,0,0,.3,96,1.1,"walnut")
        for x in (-31,0,31):
            box(x,sign*47.8,8,21,.55,12,"walnut")
            box(x,sign*47.43,8.55,19.9,.20,10.9,"midnight",front="moon" if x==0 else "stars")
            box(x,sign*47.21,8.4,.38,.26,11.2,"cream")
            box(x,sign*47.21,13.3,20.4,.26,.28,"cream")
            box(x,sign*47.4,7.75,22,1.2,.52,"cream")
        for y in (-31,0,31):
            box(sign*47.75,y,6,.65,23,13,"walnut")
            # Side-wall panels face the room.
            x=sign*47.38
            pts=((x,y-10.9,6.55),(x,y+10.9,6.55),(x,y+10.9,18.45),(x,y-10.9,18.45))
            quad(pts if sign<0 else (pts[1],pts[0],pts[3],pts[2]),"blueprint" if y==0 else "window")
        for y in (-45,-21,21,45):
            box(0,y,21.9,96,.75,.8,"walnut")
    box(0,0,22.7,98,98,.6,"midnight")
    # A telescope on a central workbench; the entire underside is a through lane.
    for x in (-8.2,8.2):
        for y in (-7.2,7.2):
            box(x,y,0,1.35,1.35,5.95,"walnut",chart="#c6a879")
            box(x,y,.12,1.46,1.46,.45,"brass")
    box(0,0,5.95,21,19,.55,"walnut",top="oak",chart="#b79063")
    box(0,0,6.5,9,8,.13,"brass",top="orbit")
    tube((0,0,6.64),(0,0,7.15),2.4,2.2,"brass")
    tube((0,0,7.15),(0,0,9.15),.75,.48,"teal")
    # Oversized enameled telescope with a hood, lens, focuser and finder.
    def axis(t,offset=0): return (t,.31*t+offset,9.7+.33*t)
    tube(axis(-3.6),axis(3.1),.68,1.03,"teal")
    for t,r in ((-3.2,.78),(-1.1,.90),(2.55,1.12)):
        tube(axis(t),axis(t+.24),r,r,"brass")
    tube(axis(3.05),axis(3.65),1.18,1.28,"iron","lens",48)
    tube(axis(-4.6),axis(-3.6),.30,.38,"iron")
    tube(axis(-1,.95),axis(1.65,.95),.18,.24,"brass")
    for sign in (-1,1):
        # Each stack climbs 6.5 m in 26 steps; alternate lanes leave the bench underside open.
        for i in range(26):
            outer=25.1-i*.60
            book(sign*4,sign*(outer+9.45)/2,i*.25,4.8,outer-9.45,.25,
                 ("atlas","ember","tide")[i%3])
        x=sign*15.5
        tube((x,0,.012),(x,0,.07),2.35,2.35,"brass","pad",48)
        plan.append((x-2.35,-2.35,x+2.35,2.35,"#77ddbd"))
        # Sheltered ends are distinct desks, with stationery and drawers for cover.
        cover="blue" if sign>0 else "wine"
        accent="tide" if sign>0 else "ember"
        y=sign*35
        for dx in (-12.7,12.7):
            box(dx,y-4.8,0,1.35,1.35,6.6,"walnut",chart="#ac8f71")
            box(dx,y+4.8,0,1.35,1.35,6.6,"walnut",chart="#ac8f71")
        box(0,y,6.6,28,12,.65,"walnut",top="oak",chart="#977e64")
        # A bentwood desk chair has a walkable seat, an open back and four separate feet.
        cx,cy=sign*9,sign*24.3
        for ox in (-1.9,1.9):
            for oy in (-1.65,1.65):
                box(cx+ox,cy+oy,0,.44,.44,3,"walnut",chart="#c2a37b")
        box(cx,cy,3,5,4.6,.5,"walnut",top=cover,chart="#b29777")
        for ox in (-1.95,1.95): box(cx+ox,cy-sign*1.9,3.5,.4,.4,3.1,"walnut")
        box(cx,cy-sign*1.9,5.45,4.4,.48,1.5,cover)
        box(-sign*9,y,0,6.4,8,6.5,cover,front="drawer",chart="#b99172")
        for j in range(3):
            book(sign*(5+j*.15),y,7.25+j*.71,8.5,5.6,.71,accent)
        tube((-sign*7,y,7.25),(-sign*7,y,7.55),2.3,2.15,"brass")
        tube((-sign*7,y,7.5),(-sign*8,y,12.4),.15,.19,"brass")
        tube((-sign*8,y,12.4),(-sign*4,y,14.4),.18,.18,"brass")
        tube((-sign*4,y,14.4),(-sign*3,y,12.8),.52,1.75,cover,"lamp")
        for j in range(3):
            book(sign*23,y-sign*5,j*.75,7.8,5.1,.75,("ember","tide","atlas")[j])
        # An open model house frames a second covered passage behind each base.
        hx,hy=-sign*22,sign*26
        for ox in (-4.1,4.1):
            box(hx+ox,hy,0,.55,10,4.6,"cream",chart="#d0b792")
        for sy in (-5,5):
            quad(((hx-4.65,hy+sy,4.42),(hx+4.65,hy+sy,4.42),(hx,hy+sy,7.1),(hx,hy+sy,7.1))
                 if sy<0 else ((hx+4.65,hy+sy,4.42),(hx-4.65,hy+sy,4.42),(hx,hy+sy,7.1),(hx,hy+sy,7.1)),"gable")
        for ox in (-4.8,4.8):
            edge=((hx+ox,hy-5.4,4.37),(hx+ox,hy+5.4,4.37),(hx,hy+5.4,7.2),(hx,hy-5.4,7.2))
            quad(edge if ox>0 else tuple(reversed(edge)),"shingles")
            quad(tuple(reversed(edge)) if ox>0 else edge,"walnut")
        # A pencil tin and sharpened colored pencils establish the room's toy scale.
        tx,ty=sign*22,sign*38
        tube((tx,ty,0),(tx,ty,4),2.1,2.3,"tin","iron")
        obstacles.append((tx-2.55,ty-2.55,tx+2.55,ty+2.55))
        plan.append((tx-2,ty-2,tx+2,ty+2,"#819b9c"))
        for i,col in enumerate(("wine","teal","brass","blue","cream")):
            a=i*2*pi/5
            bot=(tx+.7*cos(a),ty+.7*sin(a),3.8)
            tip=(tx+1.95*cos(a),ty+1.95*sin(a),7.7+i*.38)
            end=(tip[0]+.22*cos(a),tip[1]+.22*sin(a),tip[2]+.92)
            tube(bot,tip,.29,.29,col,sides=6)
            tube(tip,end,.29,.06,"paper",col,sides=6)
        # Side galleries, drawers and giant cotton reels break the long floor sightlines.
        for i,yy in enumerate((-22,0,22)):
            x=sign*38
            box(x,yy,0,9.8,9,3.15,cover,front="drawer",chart="#899c99")
            box(x,yy,3.15,10.2,9.4,.28,"walnut",top="oak")
            book(x,yy,3.43,7.6,5.3,1,("atlas","tide","ember")[i])
            if i!=1:
                for k in range(6):
                    bx=x-3.5+1.36*k
                    box(bx,yy,4.43,1.16,4,3.2+(k*7%4)*.58,("teal","wine","blue")[k%3],top="pages",
                        front="spine" if k%2 else ("tide","ember","atlas")[k%3])
        # Hand-built hanging planets break up the ceiling silhouette above the side aisles.
        for j in range(3):
            px,py=sign*(18+5*j),sign*(34-4*j)
            pz,r=16+j*.65,1.25+.32*j
            tube((px,py,pz+r),(px,py,22.6),.045,.045,"brass",sides=8)
            for band in range(8):
                a=-pi*.5+band*pi/8; b=a+pi/8
                tube((px,py,pz+r*sin(a)),(px,py,pz+r*sin(b)),max(.02,r*cos(a)),
                     max(.02,r*cos(b)),("brass",cover,"cream")[j],sides=20)
        for px,py in ((sign*22,sign*12),(sign*26,-sign*20)):
            tube((px,py,0),(px,py,.32),2.45,2.45,"walnut")
            tube((px,py,.32),(px,py,3.4),1.86,1.86,cover)
            for k in range(11):
                tube((px,py,.4+k*.26),(px,py,.5+k*.26),1.94,1.94,cover)
            tube((px,py,3.4),(px,py,3.75),2.45,2.45,"walnut","orbit")
            obstacles.append((px-2.6,py-2.6,px+2.6,py+2.6))
            plan.append((px-2.4,py-2.4,px+2.4,py+2.4,"#bea878"))
        # Flat woven runners mark protected routes.
        for yy in (-26,-10,6,22):
            x=sign*29.5
            quad(((x-2,yy,.012),(x+2,yy,.012),(x+2,yy+15.9,.012),(x-2,yy+15.9,.012)),"rug")
    tube((15.6,47.62,13),(15.6,46.98,13),2.6,2.6,"brass","clock",48)


def bake():
    OUT.mkdir(parents=True,exist_ok=True)
    (OUT/"Facades").mkdir(exist_ok=True)
    for name in NAMES: paint(name)
    atlas.save(OUT/"Facades/Kannai_0.jpg",quality=95,subsampling=0)
    scene()
    with (OUT/"district.mesh").open("wb") as f:
        f.write(b"MW04"+struct.pack("<I",10)+bytes(9*4)+struct.pack("<I",len(verts)//8))
        f.write(verts.tobytes())
    nav=bytearray(250*250)
    for row in range(250):
        for col in range(250):
            x,y=col*2-249,249-row*2
            if max(abs(x),abs(y))>46 or any(l<x<r and b<y<t for l,b,r,t in obstacles): continue
            nav[row*250+col]=2
    (OUT/"district.nav").write_bytes(b"MWN1"+struct.pack("<I",250)+nav+bytes(4*len(nav)))
    sheet=Image.new("RGB",(1024,1024),"#15202b"); d=ImageDraw.Draw(sheet)
    def pt(x,y): return (round((x+50)*10.24),round((50-y)*10.24))
    d.rectangle((pt(-48,48),pt(48,-48)), fill="#39414a",outline="#dbcba7",width=5)
    for i in range(-40,50,10):
        d.line([pt(i,-47.7),pt(i,47.7)], fill="#47505a")
        d.line([pt(-47.7,i),pt(47.7,i)], fill="#47505a")
    for l,b,r,t,c in plan: d.rectangle([pt(l,t),pt(r,b)],fill=c,outline="#343e45",width=2)
    sheet.save(OUT/"chart.png")
    (OUT/"district.json").write_text('{"name":"Midnight Observatory"}\n',encoding="utf8")
    selector=Image.new("RGB",(1280,720),"#17232c")
    selector.paste(sheet.resize((584,584),Image.Resampling.LANCZOS),(574,72))
    selector.save(OUT/"selector.png")


if __name__=="__main__":
    bake()
