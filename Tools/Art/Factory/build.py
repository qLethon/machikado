# /// script
# dependencies = ["numpy", "pillow", "scipy"]
# ///
"""Bake an original, mirrored die-casting toy factory in Mapwar's game metres.

The official Cast Factory overview shows an outdoor miniature manufacturing plant
with a sawtooth industrial skyline and shipping yard. Its dimensions aren't
published. This arena uses its own 96 x 64 m footprint, scenery and materials.
Reference: https://www.gungho.co.jp/jp/news/uploads/pdf/pr20110112.pdf
"""
from pathlib import Path
import json
import struct

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage
from scipy.spatial import ConvexHull

from overview import render_overview
from surfaces import COLORS, Finishes, paint_floor


OUT = Path(__file__).resolve().parents[3] / "Content/District/Factory"
GRID = 60
TRI = np.array([[0, 1, 2], [0, 2, 3]])
SQUARE = np.array([[0, 1], [1, 1], [1, 0], [0, 0]], dtype=float)


def triangles(points, uv):
    points=np.asarray(points,dtype=float)
    n=np.cross(points[:,1]-points[:,0],points[:,2]-points[:,0])
    n/=np.maximum(1e-12,np.linalg.norm(n,axis=1,keepdims=True))
    return np.concatenate((points,uv,np.broadcast_to(n[:,None,:],points.shape)),axis=2).astype("<f4")


class Scene:
    def __init__(self, finishes):
        self.finishes=finishes
        self.parts=[]
        self.chart_cutaways=set()

    def add(self, material, polygons):
        pos,uv=zip(*polygons)
        self.parts.append((material,triangles(np.concatenate(pos),self.finishes.uv(material,np.concatenate(uv)))))

    def panel(self,points,key):
        self.add(key,[(np.asarray(points)[TRI],SQUARE[TRI])])

    def sign(self,x,y,z,w,h,key,front=-1):
        a=w/2* -front
        self.panel([(x-a,y,z),(x+a,y,z),(x+a,y,z+h),(x-a,y,z+h)],key)

    def box(self,x,y,z,w,d,h,key):
        x0,x1=x-w/2,x+w/2
        y0,y1=y-d/2,y+d/2
        z1=z+h
        v=np.array([(x0,y0,z),(x1,y0,z),(x1,y1,z),(x0,y1,z),
                    (x0,y0,z1),(x1,y0,z1),(x1,y1,z1),(x0,y1,z1)])
        faces=np.array([(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7),(3,2,1,0),(4,5,6,7)])
        # Enamel panels have a single framed face. Sheet goods and masonry
        # repeat at a fixed world size, including on the 48 m retaining wall.
        repeat={"brick":(2.80,1.52),"window":(6.2,2.48),"grate":(3.2,2.4)}.get(key)
        if repeat is None:
            self.add(key,[(v[f][TRI],SQUARE[TRI]) for f in faces])
            return
        polygons=[]
        for face in faces:
            origin,second,_,fourth=v[face]
            across,up=second-origin,fourth-origin
            tiles_x,tiles_y=np.array([np.linalg.norm(across),np.linalg.norm(up)])/repeat
            for row in range(int(np.ceil(tiles_y))):
                for col in range(int(np.ceil(tiles_x))):
                    u,vv=min(1.,tiles_x-col),min(1.,tiles_y-row)
                    corner=origin+across*(col/tiles_x)+up*(row/tiles_y)
                    right,high=across*(u/tiles_x),up*(vv/tiles_y)
                    quad=np.array([corner,corner+right,corner+right+high,corner+high])
                    uv=np.array([(0,1),(u,1),(u,1-vv),(0,1-vv)])
                    polygons.append((quad[TRI],uv[TRI]))
        self.add(key,polygons)

    def pipe(self,a,b,r,key,r2=None,n=16):
        a,b=np.asarray(a,float),np.asarray(b,float)
        direction=(b-a)/np.linalg.norm(b-a)
        u=np.cross(direction, [0,0,1] if abs(direction[2])<.88 else [0,1,0])
        u/=np.linalg.norm(u)
        v=np.cross(direction,u)
        t=np.arange(n+1)*2*np.pi/n
        ring=u*np.cos(t)[:,None]+v*np.sin(t)[:,None]
        low,hi=a+r*ring,b+(r if r2 is None else r2)*ring
        polys=[]
        for k in range(n):
            p=np.array([low[k],low[k+1],hi[k+1],hi[k]])
            uv=np.array([(k/n,1),((k+1)/n,1),((k+1)/n,0),(k/n,0)])
            polys.append((p[TRI],uv[TRI]))
            tex=.5+np.array([[0.,0.],[np.cos(t[k]),np.sin(t[k])],[np.cos(t[k+1]),np.sin(t[k+1])]])*.48
            polys.extend([(np.array([[b,hi[k],hi[k+1]]]),tex[None]),
                          (np.array([[a,low[k+1],low[k]]]),tex[[0,2,1]][None])])
        self.add(key,polys)

    def upright(self,x,y,bottom,top,r,key,**kwargs):
        self.pipe((x,y,bottom),(x,y,top),r,key,**kwargs)


def cast_hall(s,side):
    """Open drive-through hall with two bays, north wall and clerestory glazing."""
    b=lambda x,y,z,w,d,h,key:s.box(side*x,y,z,w,d,h,key)
    accent="teal" if side>0 else "clay"
    b(22,22.7,0,22,.6,6.25,"brick")
    b(22,22.68,3.8,21.9,.65,2.35,"window")
    for x,w in [(12.35,2.7),(21.25,2.5),(31.1,3.8)]:
        b(x,8.3,0,w,.62,4.65,"brick")
    b(22,8.3,4.65,22,.68,1.65,"window")
    b(22,8.25,6.3,22.45,1,.34,"chalk")
    b(22,22.75,6.3,22.45,.9,.34,"chalk")
    for x in (11,18.3,25.7,33):
        for y in (8.22,22.77):
            b(x,y,0,.49,1.05,6.6,"ink")
            b(x,y,0,.7,1.22,.42,"steel")
        b(x,15.4,5.75,.38,14.6,.42,"amber")
    for i in range(3):
        x0,x1=11+i*22/3,11+(i+1)*22/3
        xa,xb=side*x0,side*x1
        roof=[(xa,7.95,6.65),(xb,7.95,8.85),(xb,23.1,8.85),(xa,23.1,6.65)]
        upper=np.asarray(roof if side==1 else roof[::-1])
        underside=upper-[0,0,.20]
        s.panel(upper,"roof")
        s.panel(underside[::-1],"steel")
        for k in range(4):
            j=(k+1)%4
            s.panel([upper[k],underside[k],underside[j],upper[j]],"chalk")
        # Glazed gables close the wedge at both ends. Both their exterior and
        # interior face the player, who can walk beneath the sawtooth roof.
        for end,front in ((8.01,-1),(23.04,1)):
            tri=np.array([(xa,end,6.45),(xb,end,6.45),(xb,end,8.65)])
            uv=np.array([(0,1),(1,1),(1,0)])
            if side*front>0:
                tri,uv=tri[::-1],uv[::-1]
            inner=tri-[0,front*.13,0]
            s.add("window",[(tri[None],uv[None]),(inner[::-1][None],uv[::-1][None])])
            for k in range(3):
                j=(k+1)%3
                s.panel([tri[k],inner[k],inner[j],tri[j]],"steel")
        b(x1,15.5,6.64,.18,15.15,2.23,"window")
        for y in (8.,23.08):
            s.pipe((xa,y,6.66),(xb,y,8.85),.16,"chalk",n=6)
        b(x1,15.5,8.79,.32,15.65,.22,"chalk")
    s.sign(side*22,7.885,4.82,5.95,1.8,"foundry_sign")
    for x in (12.4,31.4):
        b(x,7.73,2.65,1.15,.28,.27,"amber")
    # Welded uprights distinguish the workshop interior from the freight apron.
    for x in (15,29):
        s.upright(side*x,20.8,0,3.05,1.35,accent)
        s.upright(side*x,20.8,3.05,3.45,1.35,"steel",r2=.65)
        s.upright(side*x,20.8,3.45,4.57,.25,"piston")
    s.pipe((side*15,20.8,4.57),(side*29,20.8,4.57),.27,"piston")


def freight(s,side):
    b=lambda x,y,z,w,d,h,key:s.box(side*x,y,z,w,d,h,key)
    accent="teal_bin" if side>0 else "clay_bin"
    def container(x,y,w,d,z,key):
        b(x,y,z,w,d,2.65,key)
        for xx in (x-w/2+.14,x+w/2-.14):
            for yy in (y-d/2+.04,y+d/2-.04):
                b(xx,yy,z,.23,.22,2.75,"chalk")
        for yy in (y-d/2,y+d/2):
            for zz in (z+.07,z+2.56):
                b(x,yy,zz,w+.13,.17,.14,"ink")
    container(16,-8.8,8.4,3.6,0,accent)
    container(25,-16,10.1,3.8,0,"cream_bin")
    container(25,-16,8.4,3.75,2.75,accent)
    for x,y in [(12.7,-23.2),(16.7,-23.2),(15.1,-26.9)]:
        s.upright(side*x,y,0,2.55,1.35,"steel")
        for z in (.10,1.92):
            s.upright(side*x,y,z,z+.26,1.43,"amber")
        s.upright(side*x,y,2.55,2.69,1.45,"ink")


def gallery(s):
    """A service gallery connects the two halls above an open floor passage."""
    top=3.06
    s.box(0,15.3,top-.24,35.1,3,.24,"grate")
    for side in (-1,1):
        for i in range(18):
            height=(i+1)*top/18
            y=5.16+(i+.5)*.48
            s.box(side*16.2,y,0,2.7,.48,height,"steel")
            s.box(side*16.2,y-.209,height-.04,2.72,.062,.04,"amber")
        for y in (14.05,16.54):
            s.box(side*7.4,y,0,.42,.45,top-.23,"steel")
            s.box(side*7.4,y,0,.65,.7,.28,"chalk")
    for y,width in ((13.86,28.8),(16.74,35.1)):
        s.box(0,y,top-.46,35.1,.18,.22,"ink")
        for x in np.linspace(-width/2,width/2,9):
            s.box(x,y,top,.1,.1,.98,"amber")
        for h in (.48,.96):
            s.box(0,y,top+h,width,.1,.08,"amber")


def winding_station(s,side):
    """Pallets, a die block and a cable drum make the stacked freight roof reachable."""
    x=side*25
    for yy in (-28.05,-23.95):
        for off in (-1.68,0,1.68):
            s.box(x+off,yy,0,.46,2.95,.50,"steel")
        for off in (-.99,0,.99):
            s.box(x,yy+off,.50,4.30,.95,.30,"cream_bin")
    s.box(x,-23.95,.8,3.86,2.67,.89,"steel")
    for dx in (-1.62,1.62):
        s.box(x+dx,-23.95,1.55,.22,2.68,.14,"stripes")
    # The yellow flanges and dark cable are readable from the yard as a distinct landing.
    y=-20.40
    s.upright(x,y,0,.24,1.61,"amber",n=24)
    s.upright(x,y,.24,3.35,1.31,"rubber",n=24)
    for i in range(11):
        z=.30+i*.28
        s.upright(x,y,z,z+.12,1.38,"ink",n=24)
    s.upright(x,y,3.35,3.60,1.61,"amber",n=24)
    s.upright(x,y,3.60,3.62,.6,"bolt",n=12)


def roadster_sprue(s):
    """A giant still-attached pair of toy roadster shells on an elevated cooling rack."""
    near,far=-16.,-22.2
    # The return rail is continuous. The feed rail has two cut gate ends opposite the press.
    s.box(0,far,5.05,37.2,1.3,.53,"teal")
    for side in (-1,1):
        x=side*17.75
        for y in (near,far):
            s.box(x,y,0,1.18,1.18,.34,"steel")
            s.box(x,y,.34,.52,.52,4.44,"ink")
            s.box(x,y,4.78,2.15,1.5,.32,"amber")
        s.box(side*9.96,near,5.05,17.28,1.3,.53,"teal")
        s.box(x,(near+far)/2,5.05,1.7,near-far,.53,"teal")
        s.box(side*1.45,near,5.05,.25,1.3,.53,"chalk")
        # The wheels have raised hubs, a chrome rim and six spoke openings.
        y=(near+far)/2
        wx=side*12.55
        for yy in (near,far):
            s.pipe((wx,yy,5.28),(wx,y,5.7),.23,"teal",n=8)
        for k in range(24):
            a,b=2*np.pi*k/24,2*np.pi*(k+1)/24
            def rim(t,r,z): return (wx+r*np.cos(t),y+r*np.sin(t),z)
            for outer,inner,z,key in ((2.05,1.67,5.96,"ink"),(1.67,1.54,5.96,"piston")):
                s.panel([rim(a,outer,z),rim(b,outer,z),rim(b,inner,z),rim(a,inner,z)],key)
            s.panel([rim(a,2.05,5.46),rim(b,2.05,5.46),rim(b,2.05,5.96),rim(a,2.05,5.96)],"rubber")
            s.panel([rim(b,1.54,5.46),rim(a,1.54,5.46),rim(a,1.54,5.96),rim(b,1.54,5.96)],"steel")
            s.panel([rim(b,2.05,5.46),rim(a,2.05,5.46),rim(a,1.54,5.46),rim(b,1.54,5.46)],"ink")
        for k in range(6):
            a=k*np.pi/3
            s.pipe((wx,y,5.65),(wx+1.62*np.cos(a),y+1.62*np.sin(a),5.72),.18,"piston",n=8)
        s.upright(wx,y,5.44,5.96,.58,"teal",n=16)
        s.upright(wx,y,5.96,6.03,.37,"bolt",n=12)
        # Long bonnet, raked glazing and a short rear wing distinguish the car from a crate.
        cx=side*5.75
        for offset in (-2.1,2.1):
            for yy in (near,far):
                s.pipe((cx+offset,yy,5.27),(cx+offset,y,5.6),.19,"teal",n=8)
        sections=[(-3.66,.76,5.53,5.89),(-2.9,1.08,5.49,6.03),(-.95,1.24,5.45,6.15),
                  (.12,1.17,5.45,6.90),(1.34,1.15,5.45,6.92),(2.15,1.27,5.46,6.18),(3.30,1.08,5.55,6.20)]
        def corners(section):
            pos,w,low,high=section
            return [(cx+side*pos,y-w,low),(cx+side*pos,y+w,low),
                    (cx+side*pos,y+w*.88,high),(cx+side*pos,y-w*.88,high)]
        def shell_face(quad,key):
            s.panel(quad if side>0 else quad[::-1],key)
        shell_face(corners(sections[0])[::-1],"ink")
        shell_face(corners(sections[-1]),"clay")
        for k,(left,right) in enumerate(zip(sections,sections[1:])):
            a,b=corners(left),corners(right)
            for j in range(4):
                key="ink" if j==0 else "window" if j==2 and k in (2,4) else "clay"
                shell_face([a[j],a[(j+1)%4],b[(j+1)%4],b[j]],key)
        for oy in (-.68,.68):
            s.box(cx+side*2.92,y+oy,6.12,.27,.13,.60,"ink")
        s.box(cx+side*2.92,y,6.66,.55,2.86,.13,"clay")


def dispatch_room(s,side):
    """Two roofed dispatch rooms. The south and north doors each turn around a baffle."""
    accent,gate=("clay","red_gate") if side<0 else ("teal","blue_gate")
    def b(x,y,z,w,d,h,key): s.box(side*x,y,z,w,d,h,key)
    def overhead(*args):
        s.chart_cutaways.add(len(s.parts))
        b(*args)
    b(33.52,0,0,.72,24.2,4.72,accent)
    overhead(40.48,0,4.72,14.92,24.9,.44,"chalk")
    b(33.36,0,4.34,.94,24.9,.41,"ink")
    for yy in (-12.,12.):
        b(44.33,yy,0,6.44,.6,4.72,accent)
        overhead(37.46,yy,3.75,7.43,.58,.97,"ink")
        overhead(37.4,yy,3.58,7.75,.77,.20,"amber")
        outward=1 if yy>0 else -1
        b(38.1,yy+outward*3.60,0,7.6,.68,3.7,accent)
        overhead(38.1,yy+outward*3.60,3.7,7.68,.80,.19,"chalk")
        b(45.9,yy*.60,0,2.2,4,1.55,"steel")
        b(45.9,yy*.60,1.55,2.23,4.1,.16,"amber")
    # Pressed panels and an enamel team plate are visible outside and from all spawn slots.
    for y in (-9,-5,5,9):
        b(33.52,y,0,.87,.24,4.34,"steel")
    for xx,normal in ((33.13,-side),(33.91,side)):
        x=side*xx
        plate=np.array([(x,-2.6,1.05),(x,2.6,1.05),(x,2.6,3.35),(x,-2.6,3.35)])
        # From the opposite side, the first vertex of the reversed winding is the
        # viewer's upper right. Keep the original triangles and turn the UVs with them.
        if normal<0:
            s.add(gate,[(plate[::-1][TRI],(1-SQUARE)[TRI])])
        else:
            s.panel(plate,gate)


def inspection_deck(s):
    """Central measuring table, two ordinary stair approaches and two upper feed rails."""
    top=4.80
    s.box(0,0,top-.40,11.6,10.4,.4,"grate")
    for side in (-1,1):
        for yy in (-3.65,3.65):
            s.box(side*4.68,yy,0,.92,1.15,top-.39,"steel")
            s.box(side*4.68,yy,0,1.4,1.52,.39,"ink")
        s.box(side*4.38,-4.68,top,2.60,.70,1.24,"teal")
        s.box(side*4.38,-4.68,top+1.24,2.68,.81,.14,"chalk")
        s.box(side*3.85,4.74,top,2.42,.60,.92,"steel")
        s.box(side*3.85,4.74,top+.92,2.48,.65,.11,"amber")
        # Rise is 20 cm; 24 full-width treads reach the platform without jumping.
        for i in range(24):
            xx=side*(17.8-(i+.5)*.5)
            h=(i+1)*.20
            s.box(xx,3.60,0,.50,3.1,h,"steel")
            s.box(xx+side*.21,3.60,h-.035,.065,3.1,.035,"amber")
        # Four shallow drops link the suspended model kit to the scanner deck.
        for i in range(4):
            length=2.68
            y=-15.75+(i+.5)*length
            h=5.58-(i+1)*.195
            s.box(side*2.53,y,h-.28,1.44,length+.02,.28,"grate")
            s.box(side*2.53,y-length/2+.04,h-.05,1.44,.08,.05,"amber")
    # Bolts at the corners leave the middle of the inspection surface clear for the scanner.
    for x in (-5.1,5.1):
        s.upright(x,-2.8,top,top+.07,.25,"bolt",n=12)


def press(s):
    """An overhead die press on four feet marks the centre without blocking it."""
    for x in (-3.8,3.8):
        for y in (-11.5,11.5):
            s.box(x,y,0,1.58,1.86,.49,"steel")
            s.box(x,y,.49,.84,1.10,7.77,"amber")
            s.box(x,y,1.15,.90,1.16,.85,"stripes")
        for z in (7.9,9.65):
            s.box(x,0,z,.62,24.55,.42,"amber")
        for i in range(6):
            y=-11.6+i*(23.2/6)
            end=y+23.2/6
            s.pipe((x,y,8.08 if i%2==0 else 9.75),(x,end,9.75 if i%2==0 else 8.08),
                   .18,"amber",n=6)
        s.box(x,0,10.08,.76,24.5,.15,"chalk")
    for y in (-11.5,0,11.5):
        s.box(0,y,8.1,8.25,.78,.84,"ink")
    s.box(0,0,9.0,7.85,3.3,.9,"chalk")
    s.upright(0,0,8.15,9.05,1.45,"ink")
    s.upright(0,0,7.80,8.62,1.8,"amber",r2=2.08)
    s.upright(0,0,7.40,7.85,1.08,"piston",r2=1.78)
    s.sign(0,-1.76,8.95,4.8,1.65,"factory_sign")


def perimeter(s):
    """A raised diorama edge plus scenery outside the playable courtyard."""
    for side in (-1,1):
        gate="blue_gate" if side>0 else "red_gate"
        metal="teal" if side>0 else "clay"
        s.box(side*48,0,-.4,.58,64.7,6.35,"brick")
        s.box(side*48,0,5.95,.88,64.75,.37,"chalk")
        s.box(side*47.74,0,.12,.63,11.5,5.43,"shutter")
        # Freestanding gate nameplate faces the approaching team.
        xx=side*47.36
        sign=[(xx,-2.6,3.18),(xx,2.6,3.18),(xx,2.6,5.51),(xx,-2.6,5.51)]
        s.panel(sign if side<0 else [sign[i] for i in (1,0,3,2)],gate)
        for y in (-23,-12,12,23):
            s.box(side*47.72,y,0,.75,.6,6.05,"ink")
        for y in (-32,32):
            s.box(side*24,y,-.4,48,.62,5.3,"brick")
            s.box(side*24,y,4.90,48,.78,.23,"chalk")
            for x in (4,12,20,28,36,44):
                s.box(side*x,y,0,.5,1,5.34,"steel")
        # Hopper silos and twin clay stacks outside the retaining wall.
        for x,y,r,h in [(40,37,3.9,13.5),(32.4,39,2.9,10.8),(46,-38,3.1,10.6)]:
            s.upright(side*x,y,-.4,h,r,"piston")
            for z in (1.6,h*.52,h-.45):
                s.upright(side*x,y,z,z+.32,r+.10,"ink")
            s.upright(side*x,y,h,h+2.65,r,"steel",r2=.45)
            s.upright(side*x,y,h+2.60,h+3.0,.55,"amber")
        for x,h in [(21.4,17.8),(25,14.7)]:
            s.upright(side*x,38,0,h,1.55,"brick",r2=1.04,n=24)
            for z in (h-.42,h-2.4):
                s.upright(side*x,38,z,z+.38,1.14,"chalk",n=24)
            s.upright(side*x,38,h,h+.22,1.20,"ink")
        # A reel house at each end frames the yard even when viewed from above.
        s.box(side*52,11,0,7.9,15.,9.8,metal)
        s.box(side*52,11,7.05,8.03,15.14,2.65,"window")
        s.box(side*52,11,9.8,8.6,15.6,.37,"chalk")
        for y in (-27.8,27.8):
            s.upright(side*42,y,0,7.2,.22,"ink",n=8)
            s.pipe((side*42,y,7.2),(side*40.1,y,7.5),.15,"steel",n=8)
            s.box(side*40.1,y,7.18,1.8,.65,.22,"chalk")


def make_scene(finishes):
    scene=Scene(finishes)
    for side in (-1,1):
        cast_hall(scene,side)
        freight(scene,side)
        winding_station(scene,side)
        dispatch_room(scene,side)
    gallery(scene)
    roadster_sprue(scene)
    inspection_deck(scene)
    press(scene)
    perimeter(scene)
    return scene


def floor_batch():
    points=np.array([(-48,-32,0),(48,-32,0),(48,32,0),(-48,32,0)])
    return triangles(points[TRI],SQUARE[TRI])


def plan(scene):
    size=1200
    def pixel(p):
        return (p[:,:2]*[1,-1]+GRID)*size/(GRID*2)
    mask=Image.new("L",(size,size),0)
    d=ImageDraw.Draw(mask)
    d.polygon([tuple(p) for p in pixel(np.array([(-48,-32),(48,-32),(48,32),(-48,32)]))],fill=255)
    chart=Image.new("RGB",(size,size),"#26383e")
    art=ImageDraw.Draw(chart)
    art.rectangle((120,280,1080,920),fill="#e7dfc6")
    for y in (7,-6,24,-26):
        art.line([(120,(GRID-y)*10),(1080,(GRID-y)*10)],fill="#d4ceb5",width=3)
    # The tactical map shows the room floor and exact side entrances under its roof.
    for side,tint in ((-1,"#d9afa0"),(1,"#9fc2bc")):
        room=pixel(np.array([(side*33.52,12),(side*47.6,-12)]))
        art.rectangle([tuple(room.min(0)),tuple(room.max(0))],fill=tint)
    roof=[]
    for index,(material,part) in enumerate(scene.parts):
        xyz=part[:,:,:3]
        # Each mesh primitive is convex. Rasterise the body-height slice for
        # navigation and use its true top polygons for the overhead map.
        if xyz[:,:,2].min()<1.56 and xyz[:,:,2].max()>.30:
            points=[]
            for a,b in ((0,1),(1,2),(2,0)):
                starts,ends=xyz[:,a],xyz[:,b]
                for z in (.31,1.55):
                    crosses=(starts[:,2]<z)!=(ends[:,2]<z)
                    u,v=starts[crosses],ends[crosses]
                    points.extend(u+(v-u)*((z-u[:,2])/(v[:,2]-u[:,2]))[:,None])
            points.extend(xyz[(xyz[:,:,2]>=.31)&(xyz[:,:,2]<=1.55)])
            if len(points)>2:
                xy=np.unique(pixel(np.asarray(points)).round(3),axis=0)
                if len(xy)>2 and np.linalg.matrix_rank(xy-xy[0],tol=1.e-7)==2:
                    outline=[tuple(p) for p in xy[ConvexHull(xy).vertices]]
                    d.polygon(outline,fill=0)
                elif len(xy)>1:
                    d.line([tuple(xy[0]),tuple(xy[-1])],fill=0,width=1)
        if index in scene.chart_cutaways:
            continue
        tops=part[part[:,:,7].mean(1)>.45]
        for t in tops:
            center=t[:,:3].mean(0)
            if abs(center[0])<48.3 and abs(center[1])<32.3:
                roof.append((center[2],material,[tuple(p) for p in pixel(t)]))
    for _,material,points in sorted(roof,key=lambda t:t[0]):
        art.polygon(points,fill=COLORS[material])
    clean=ndimage.distance_transform_edt(np.asarray(mask)>0)>.59*size/(GRID*2)
    row,col=np.indices((GRID,GRID))
    xs,ys=2*col+1-GRID,GRID-1-2*row
    sampled=clean[((GRID-ys)*10).astype(int),((GRID+xs)*10).astype(int)]
    # The raster's integer coverage of an edge can occupy one more subpixel
    # on one side. Retain the common clearance of each pair of mirrored cells.
    sampled &= np.fliplr(sampled).copy()
    components,_=ndimage.label(sampled)
    red=(int((GRID-1)/2),int((GRID-39)/2))
    conn=components[red]
    if not conn:
        raise ValueError("Factory spawn is blocked")
    cells=np.where(components==conn,2,0).astype("u1")
    if not np.array_equal(cells,np.fliplr(cells)):
        raise ValueError("Walkable factory grid must be mirror-symmetric")
    for x in (-39,39,-35,35):
        for y in (1,5,-3,9,-7):
            if not cells[(GRID-y)//2,(GRID+x)//2]:
                raise ValueError(f"Unreachable spawn {(x,y)}")
    return cells,chart


def build():
    atlas=Finishes()
    scene=make_scene(atlas)
    ground=floor_batch()
    contacts=ground.copy()
    contacts[:,:,3]=-2
    cells,chart=plan(scene)
    facade=OUT/"Facades"
    facade.mkdir(parents=True,exist_ok=True)
    atlas.image.save(facade/"Kannai_0.jpg",quality=95,subsampling=0)
    pavement=paint_floor()
    pavement.save(facade/"Kannai_1.jpg",quality=94,subsampling=0)
    solids=np.concatenate([part for _,part in scene.parts])
    with (OUT/"district.mesh").open("wb") as f:
        blocks=[contacts,*([np.empty((0,3,8))]*8),solids,ground]
        f.write(struct.pack("<4sI",b"MW04",len(blocks)))
        for block in blocks:
            f.write(struct.pack("<I",len(block)*3))
            f.write(block.astype("<f4",copy=False).tobytes())
    (OUT/"district.nav").write_bytes(struct.pack("<4sI",b"MWN3",GRID)+cells.tobytes()+bytes(cells.size*4))
    (OUT/"water.mesh").write_bytes(struct.pack("<4sI",b"MWW1",0))
    chart.save(OUT/"chart.png")
    selector=Image.new("RGB",(1280,720),"#1d272d")
    # The live menu draws the title above this slot and map controls below it.
    preview=render_overview(solids,ground,atlas.image,pavement)
    selector.paste(preview.resize((350,126),Image.Resampling.LANCZOS),(74,88))
    selector.paste(chart.resize((584,584),Image.Resampling.LANCZOS),(574,72))
    selector.save(OUT/"selector.png")
    (OUT/"district.json").write_text(json.dumps({"name":"トイキャスト工場","playable_metres":[96,64]},
                                                ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
    print(f"Toy Cast Works: {len(solids)+len(ground)} triangles, {np.count_nonzero(cells)} navigable cells")


if __name__=="__main__":
    build()
