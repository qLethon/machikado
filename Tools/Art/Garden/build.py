# /// script
# dependencies = ["numpy", "pillow", "scipy"]
# ///
"""Build the court, embroidered parterres and waterworks of the Fountain Garden."""
import json
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

from surfaces import COLORS, Finishes

sys.path.append(str(Path(__file__).resolve().parents[1] / "Factory"))
from overview import render_overview

OUT = Path(__file__).resolve().parents[3] / "Content/District/FountainGarden"
GRID = 60
TRI = np.array([[0, 1, 2], [0, 2, 3]])
UV = np.array([[0, 1], [1, 1], [1, 0], [0, 0]], float)
EMPTY = np.empty((0, 3, 8), "<f4")
TILES = {"limestone": (3.2, 1.65), "paving": (3.2, 3.2), "gravel": (2.2, 2.2),
         "grass": (2, 2), "waterbed": (2, 2), "hedge": (2, 1.4), "copper": (3, 3)}


def rect(x0, y0, x1, y1, z):
    return np.array([(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], float)


class Garden:
    def __init__(self, atlas):
        self.atlas = atlas
        self.parts = []
        self.floor = []
        self.water = []
        self.cutaway = False

    def mesh(self, key, xyz, uv, floor=False, smooth=None):
        xyz = np.asarray(xyz, float).reshape(-1, 3, 3)
        uv = self.atlas.uv(key, np.asarray(uv).reshape(-1, 3, 2))
        norm = np.cross(xyz[:, 1]-xyz[:, 0], xyz[:, 2]-xyz[:, 0])
        length = np.linalg.norm(norm, axis=1)
        keep = length > 1.e-8
        if not np.any(keep):
            return
        if smooth is None:
            norm = np.repeat((norm[keep] / length[keep, None])[:, None], 3, axis=1)
        else:
            norm = np.asarray(smooth).reshape(-1, 3, 3)[keep]
        block = np.concatenate((xyz[keep], uv[keep], norm), axis=2).astype("<f4")
        self.parts.append((key, block, self.cutaway, floor))
        if floor:
            self.floor.append(block)

    def quad(self, key, p, *, tile=False, floor=False):
        p = np.asarray(p, float)
        if tile and key in TILES:
            span = np.array([np.linalg.norm(p[1]-p[0]), np.linalg.norm(p[3]-p[0])]) / TILES[key]
            nx, ny = np.maximum(1, np.ceil(span).astype(int))
            u = np.linspace(0, 1, nx+1)
            v = np.linspace(0, 1, ny+1)
            # Bilinear interpolation also covers the splayed sides of hipped roofs.
            rows = (p[0]*(1-u[:, None])+p[1]*u[:, None])[None, :, :] * (1-v[:, None, None])
            rows = rows + (p[3]*(1-u[:, None])+p[2]*u[:, None])[None, :, :]*v[:, None, None]
            corners = np.stack((rows[:-1, :-1], rows[:-1, 1:], rows[1:, 1:], rows[1:, :-1]), axis=2)
            xyz = corners.reshape(-1, 4, 3)[:, TRI]
            uv = np.broadcast_to(UV[TRI], (*xyz.shape[:-1], 2))
            self.mesh(key, xyz, uv, floor)
        else:
            self.mesh(key, p[TRI], UV[TRI], floor)

    def box(self, x, y, z, w, d, h, key, tile=False):
        bottom = rect(x-w/2, y-d/2, x+w/2, y+d/2, z)
        top = bottom+[0, 0, h]
        self.quad(key, top, tile=tile)
        self.quad(key, bottom[::-1], tile=tile)
        for i in range(4):
            j = (i+1) % 4
            self.quad(key, [bottom[i], bottom[j], top[j], top[i]], tile=tile)

    def lathe(self, x, y, profile, key, sides=18, sy=1., lobes=0., phase=0., tiled_bed=False):
        a = np.linspace(0, 2*np.pi, sides+1) + phase
        contour = 1+lobes*np.cos(a*8)
        rings = np.array([np.column_stack((x+r*contour*np.cos(a), y+sy*r*contour*np.sin(a),
                                           np.full_like(a,z))) for z,r in profile])
        chunks = np.stack((rings[:-1, :-1], rings[:-1, 1:], rings[1:, 1:], rings[1:, :-1]), axis=2)
        mesh = chunks.reshape(-1, 4, 3)[:, TRI]
        uv = np.broadcast_to(UV[TRI], (*mesh.shape[:-1], 2)).copy()
        # Circumferential seams repeat at a real-world frequency. All petals on
        # each tier share the same world-aligned highlight from their normals.
        reps = max(1, round(2*np.pi*max(p[1] for p in profile)/2.1))
        repeat_segments = max(1, round(sides / reps))
        left = np.tile((np.arange(sides) % repeat_segments)/repeat_segments, len(profile)-1)
        uv[..., 0] = left[:, None, None]+uv[..., 0]/repeat_segments
        self.mesh(key, mesh, uv)
        for ring, (z, radius), sign in [(rings[0], profile[0], -1), (rings[-1], profile[-1], 1)]:
            if radius < .001:
                continue
            if tiled_bed and sign>0:
                self.basin_floor(ring[:-1],z)
                continue
            tris = np.stack((np.tile([x,y,z], (sides,1)), ring[:-1], ring[1:]), axis=1)
            if sign < 0:
                tris = tris[:, ::-1]
            uv = .5+(tris[:, :, :2]-[x,y])/[2.22*radius,2.22*radius*sy]
            self.mesh(key, tris, np.clip(uv,0,1))

    def basin_floor(self, perimeter, z):
        # Clip each two-metre mosaic patch to the actual inside edge of the rim.
        tile=np.array(TILES["waterbed"])
        boundary=perimeter[:,:2]
        lo=np.floor(boundary.min(0)/tile).astype(int)
        hi=np.ceil(boundary.max(0)/tile).astype(int)
        for i in range(lo[0],hi[0]):
            for j in range(lo[1],hi[1]):
                origin=np.array([i,j])*tile
                poly=boundary
                for axis in range(2):
                    for offset,sign in [(0,1),(tile[axis],-1)]:
                        edge=origin[axis]+offset
                        clipped=[]
                        for a,b in zip(poly,np.roll(poly,-1,axis=0)):
                            da,db=(a[axis]-edge)*sign,(b[axis]-edge)*sign
                            if da>=0:
                                clipped.append(a)
                            if (da>0 and db<0) or (da<0 and db>0):
                                clipped.append(a+(b-a)*da/(da-db))
                        poly=np.asarray(clipped)
                if len(poly)<3:
                    continue
                xyz=np.column_stack((poly,np.full(len(poly),z)))
                tri=np.array([(0,k,k+1) for k in range(1,len(poly)-1)])
                uv=np.clip((poly-origin)/tile,0,1)
                self.mesh("waterbed",xyz[tri],uv[tri])

    def tube(self, points, radii, key, sides=7):
        points = np.asarray(points, float)
        tangent = np.gradient(points, axis=0)
        tangent /= np.linalg.norm(tangent, axis=1)[:, None]
        ref = [0,0,1] if max(abs(tangent[:, 2]))<.95 else [0,1,0]
        u = np.cross(tangent, ref)
        u /= np.linalg.norm(u,axis=1)[:,None]
        v = np.cross(tangent,u)
        a = np.linspace(0,2*np.pi,sides+1)
        normals = u[:,None]*np.cos(a)[None,:,None]+v[:,None]*np.sin(a)[None,:,None]
        rings = points[:,None]+normals*np.broadcast_to(radii,(len(points),))[:,None,None]
        spec = lambda q: np.stack((q[:-1,:-1],q[:-1,1:],q[1:,1:],q[1:,:-1]),axis=2).reshape(-1,4,3)[:,TRI]
        xyz = spec(rings)
        self.mesh(key,xyz,np.broadcast_to(UV[TRI],(*xyz.shape[:-1],2)),smooth=spec(normals))

    def disc_water(self, x, y, z, rx, ry, sides=64):
        a = np.linspace(0,2*np.pi,sides+1)
        r = np.column_stack((x+rx*np.cos(a),y+ry*np.sin(a),np.full_like(a,z)))
        self.water.extend(np.stack((np.tile([x,y,z],(sides,1)),r[:-1],r[1:]),axis=1))


def landscape(g):
    # Surface patches and their identical street contacts replace the ground
    # underneath each ramp and canal. The collision query has one true height.
    xs = [-48,-35,-25,-20.25,-16,-7,7,16,20.25,25,35,48]
    ys = [-32,-27,-21.7,-16.3,-7,-3.8,3.8,7,16.3,21.7,27,32]
    for x0,x1 in zip(xs,xs[1:]):
        for y0,y1 in zip(ys,ys[1:]):
            x,y=abs((x0+x1)/2),abs((y0+y1)/2)
            channel = 16<x<20.25 and y<27
            bridge = channel and (y<3.8 or 16.3<y<21.7)
            terrace = x<7 and y<7
            ramp = 7<x<16 and y<3.8
            key = "paving" if terrace or ramp or bridge or y<3.8 or 16.3<y<21.7 else "gravel"
            if (x>35 and y>21.7) or (25<x<35 and 3.8<y<16.3) or (25<x<35 and 21.7<y<27) or (
                    7<x<16 and 7<y<16.3) or (7<x<16 and 21.7<y<27):
                key = "grass"
            if channel:
                bed = rect(x0,y0,x1,y1,-.28)
                g.quad("waterbed",bed,tile=True,floor=not bridge)
                g.water.extend((bed+[0,0,.18])[TRI])
                if not bridge:
                    continue
            p = rect(x0,y0,x1,y1,2.7 if terrace else 0)
            if ramp:
                p[:,2] = (16-np.abs(p[:,0]))*.3
            g.quad(key,p,tile=True,floor=True)
    # Terrace base, chamfered cornices, ramp cheek walls and crest panels.
    for s in (-1,1):
        g.box(0,s*6.91,0,14,.18,2.7,"limestone",True)
        for z,d,h,key in [(.14,.27,.18,"marble"),(2.38,.25,.14,"marble")]:
            g.box(0,s*6.94,z,14,d,h,key)
        for x in (-6.72,-2.18,2.18,6.72):
            g.box(x,s*7.02,.38,.33,.13,1.91,"marble")
            for z in (.35,2.18):
                g.box(x,s*7.025,z,.52,.16,.13,"marble")
        for x in (-4.45,4.45):
            for off in (-1.81,1.81):
                g.box(x+off,s*7.015,.61,.08,.065,1.39,"marble")
            for z in (.60,1.93):
                g.box(x,s*7.015,z,3.69,.065,.08,"marble")
        # A shell carved in shallow relief below the central cornice. Keep
        # the raised stone below the takeoff and landing edge of the plinths.
        a=np.linspace(0,2*np.pi,41)
        g.tube(np.column_stack((.94*np.cos(a),np.full_like(a,s*7.04),
                                1.35+.87*np.sin(a))),.082,"marble",8)
        for a in np.linspace(.16*np.pi,.84*np.pi,9):
            t=np.linspace(0,1,6)
            g.tube(np.column_stack((.74*np.cos(a)*t,np.full_like(t,s*7.07),
                                    .94+np.sin(a)*t+.08*np.sin(t*np.pi))),
                   .025+.036*np.sin(t*np.pi),"marble",6)
        for y in (-5.4,5.4):
            g.box(s*6.92,y,0,.16,3.2,2.7,"limestone",True)
        for y in (-3.8,3.8):
            p = np.array([(s*7,y,0),(s*16,y,0),(s*16,y,.03),(s*7,y,2.7)])
            g.quad("limestone",p if s*y<0 else p[::-1],tile=True)
        for xx in (16,20.25):
            for lo,hi in [(-27,-21.7),(-16.3,-3.8),(3.8,16.3),(21.7,27)]:
                g.box(s*xx,(lo+hi)/2,-.28,.21,hi-lo,.41,"marble")
        for y in (-27,27):
            g.box(s*18.125,y,-.28,4.45,.22,.41,"marble")
        for y in (-19,0,19):
            width = 7.6 if y==0 else 5.4
            for sign in (-1,1):
                yy = y+sign*(width/2-.12)
                g.box(s*18.125,yy,-.25,4.58,.27,.35,"limestone")
                # A solid parapet behind the turned stonework shelters a crouching
                # runner for the length of the bridge; the deck stays open end to end.
                g.box(s*18.125,yy,.09,4.18,.20,1.02,"limestone",True)
                for xx in (16.14,20.10):
                    plinth(g,s*xx,yy,0,.55,1.25)
                g.box(s*18.125,yy,1.09,4.18,.34,.13,"marble")
                for off in np.linspace(-1.55,1.55,7):
                    baluster(g,s*18.125+off,yy,.10,1.0,.15)
                if y==0 or sign*y<0:
                    bridge_cartouche(g,s*18.125,yy)
        for yy,h,d in [(-12,.78,2.22),(-9.3,2.46,2.12)]:
            plinth(g,s*4,yy,0,2.0,h,d)


def plinth(g,x,y,z,w,h,d=None):
    d = w if d is None else d
    g.box(x,y,z,w,d,h*.15,"marble")
    g.box(x,y,z+h*.15,w*.87,d*.87,h*.69,"limestone")
    g.box(x,y,z+h*.84,w,d,h*.16,"marble")


def baluster(g,x,y,z,h,r):
    profile=[(z+h*k,r*s) for k,s in [(0,.85),(.12,.85),(.2,.5),(.4,.81),(.55,.93),(.76,.46),(.88,.69),(1,.7)]]
    g.lathe(x,y,profile,"limestone",8)


def bridge_cartouche(g,x,y):
    # A raised blind panel and its shaped coping follow the bridge parapet.
    # The centre crossing has two protected sides; outer bridges look into the pools.
    u=np.linspace(-1,1,13)
    xs=x+u*2.04
    crest=1.94+.34*(1-u*u)**2
    for side in (-1,1):
        low=np.column_stack((xs,np.full_like(xs,y+side*.13),np.full_like(xs,1.18)))
        high=low.copy()
        high[:,2]=crest
        lip=high+[0,side*.058,.016]
        top=lip+[0,0,.088]
        for edge_a,edge_b,key in ((low,high,"limestone"),(high,lip,"marble"),(lip,top,"marble")):
            for i in range(len(xs)-1):
                face=np.array([edge_a[i],edge_a[i+1],edge_b[i+1],edge_b[i]])
                # Keep the stone courses continuous across the curved outline.
                # Repeat the atlas tile twice across the full span of the panel.
                left=(i%6)/6
                right=left+1/6
                uv=np.column_stack(([left,right,right,left],(2.55-face[:,2])/1.65))
                indices=TRI if side<0 else 3-TRI
                g.mesh(key,face[indices],uv[indices])
    for i in range(len(xs)-1):
        g.quad("marble",[(xs[i],y-.188,crest[i]+.104),(xs[i+1],y-.188,crest[i+1]+.104),
                         (xs[i+1],y+.188,crest[i+1]+.104),(xs[i],y+.188,crest[i]+.104)])
    for xx in xs[[0,-1]]:
        plinth(g,xx,y,1.21,.48,.91)
    # The shell relief identifies a crossing even when its far exit is hidden.
    for side in (-1,1):
        g.tube([(x-.32,y+side*.15,1.64),(x-.21,y+side*.15,1.52),
                (x,y+side*.15,1.47),(x+.21,y+side*.15,1.52),(x+.32,y+side*.15,1.64)],.032,"marble",6)
        for angle in np.linspace(.12*np.pi,.88*np.pi,7):
            g.tube([(x,y+side*.15,1.54),
                    (x+.33*np.cos(angle),y+side*.15,1.57+.39*np.sin(angle))],.039,"marble",6)


def garden_screen(g, start, end, height, hedge=False, end_piers=(True,True)):
    """Coped limestone with masonry piers or clipped greenery in a stone planter."""
    a,b=np.array(start),np.array(end)
    along=np.abs(b-a)
    centre=(a+b)*.5
    thick_axis=along==0
    if np.count_nonzero(thick_axis)!=1:
        raise ValueError("Garden walls follow a court axis")
    def course(z,depth,h,finish):
        footprint=np.where(thick_axis, depth, along)
        g.box(*centre,z,*footprint,h,finish,tile=True)

    course(0,.63,.17,"marble")
    course(.16,.48,(.67 if hedge else height-.14)-.16,"limestone")
    if hedge:
        course(.63,.66,.12,"marble")
        course(.72,.56,height-.84,"hedge")
        course(height-.12,.46,.12,"hedge")
    else:
        course(height-.17,.54,.09,"limestone")
        course(height-.08,.64,.08,"marble")
        if height>1.55:
            course(.36,.53,.10,"marble")

    bays=int(np.ceil(max(along)/4.9))
    for i in range(bays+1):
        if (i==0 and not end_piers[0]) or (i==bays and not end_piers[1]):
            continue
        x,y=a+(b-a)*(i/bays)
        g.box(x,y,0,.83,.83,.19,"marble")
        g.box(x,y,.19,.65,.65,height-.21,"limestone",True)
        g.box(x,y,height-.045,.78,.78,.15,"marble")
        if hedge and height>1.55:
            g.box(x,y,height+.105,.56,.56,.09,"limestone")


def garden_rooms(g):
    for side in (-1,1):
        for end in (-1,1):
            def screen(ax,ay,bx,by,h,hedge=False,piers=(True,True)):
                garden_screen(g,(side*ax,end*ay),(side*bx,end*by),h,hedge,piers)

            # The back of the rose court shelters the walk out of each loggia.
            # Its return opens towards the outer bridge, away from the centre.
            screen(24.9,13.55,41.6,13.55,2.52)
            screen(41.6,13.55,41.6,16.9,2.14,True,(False,True))
            screen(25.1,3.05,25.1,10.1,2.44,True)
            screen(25.1,3.05,28.15,3.05,1.20,False,(False,True))
            screen(20.75,13.45,20.75,16.15,2.18,True)
            screen(20.75,16.15,26.85,16.15,2.34,False,(False,True))

            # Inner parterres and the canal bank give a choice of an occluded
            # path or a rail to look over. Water and all three crossings stay visible.
            screen(15.5,5.25,15.5,12.0,1.17)
            screen(15.5,12.0,15.5,14.5,2.28,True,(False,True))
            screen(9.1,5.45,15.45,5.45,2.38,True,(True,False))
            screen(6.45,15.8,14.9,15.8,2.48)
            screen(6.45,10.2,6.45,15.8,2.18,True,(True,False))

            # Offset openings interrupt the formerly straight promenade. The
            # passage at y=17.2 clears a full body between these two courses.
            screen(10.8,18.55,10.8,24.1,2.42,True)
            screen(10.8,24.1,14.2,24.1,1.18,False,(False,True))
            screen(36.9,21.4,36.9,28.5,2.32,True)
            screen(32.6,21.4,36.9,21.4,1.19,False,(True,False))

    for end in (-1,1):
        # Shelter at the pool approach, with low wings framing the fountain.
        y=end*16.55
        garden_screen(g,(-5.45,y),(-2.2,y),1.17,end_piers=(True,False))
        garden_screen(g,(-2.2,y),(2.2,y),2.13,hedge=True)
        garden_screen(g,(2.2,y),(5.45,y),1.17,end_piers=(False,True))


def fountain(g):
    x,y,z=0,3,2.7
    # The rim folds inward to expose a true low bed, then the water material
    # fills that aperture. Each upper scalloped bowl has its own pool and lip.
    g.lathe(x,y,[(z,2.74),(z+.12,2.86),(z+.28,2.77),(z+.37,2.87),
                 (z+.46,2.84),(z+.46,2.56),(z+.12,2.43)],"marble",64,tiled_bed=True)
    g.disc_water(x,y,z+.34,2.52,2.52)
    g.lathe(x,y,[(z+.15,.78),(z+.37,.85),(z+.58,.63),(z+.64,.73),
                 (z+1.13,.42),(z+1.30,.52),(z+1.36,.40)],"bronze",32,lobes=.055)
    for height,r in [(1.30,1.71),(2.56,1.02),(3.49,.54)]:
        h=z+height
        g.lathe(x,y,[(h,.22*r),(h+.12,.47*r),(h+.32,.82*r),(h+.42,r),
                     (h+.51,1.02*r),(h+.56,.98*r),(h+.40,.86*r)],"marble",64,lobes=.045)
        g.disc_water(x,y,h+.49,.92*r,.92*r)
        g.lathe(x,y,[(h+.46,.24*r),(h+.60,.28*r),(h+.68,.23*r),
                     (h+.90,.12*r),(h+1.27,.24*r)],"gilt",20,lobes=.06)
    # Fan of eight clear, separated jets. Their parabolas meet the basin water.
    for angle in np.arange(8)*np.pi/4+np.pi/8:
        t=np.linspace(0,1,10)
        r=2.30-1.48*t
        g.tube(np.column_stack((r*np.cos(angle),y+r*np.sin(angle),
                                z+.36+1.42*t+3.9*t*(1-t))),
               .049-.024*t,"spray",6)
        for radius,height,to_z in [(1.62,1.77,.34),(.95,3.03,1.80)]:
            r=radius+.30*t
            g.tube(np.column_stack((r*np.cos(angle),y+r*np.sin(angle),
                                    z+height+(to_z-height)*t*t)),
                   .038-.011*t,"spray",5)
    g.tube([(0,y,z+4.55),(0,y,z+5.25),(0,y,z+5.49)],[.10,.073,.016],"spray",10)


def topiary(g,x,y,h,shape="spire",z=0):
    g.lathe(x,y,[(z,.18),(z+h*.3,.115)],"trunk",8)
    if shape=="spire":
        profile=[(.13,.25),(.23,.62),(.43,1),(.62,.80),(.77,.51),(.93,.22),(1,.025)]
        r=h*.15
    else:
        profile=[(.31,.18),(.38,.64),(.50,.94),(.66,1),(.81,.87),(.94,.55),(1,.08)]
        r=h*.255
    g.lathe(x,y,[(z+k*h,r*w) for k,w in profile],
            "cypress" if shape=="spire" else "hedge",16,phase=.11*(x+y))


def flowerbed(g,x,y,rx,ry,key):
    # Formal broderie: a low continuous clipped oval, its flower-filled
    # interior, and separately modelled blossoms rising above the foliage.
    g.lathe(x,y,[(.005,rx+.18),(.14,rx+.18),(.16,rx+.02)],"limestone",32,ry/rx)
    g.lathe(x,y,[(.15,rx),(.39,rx),(.51,rx-.12),(.51,rx-.37),(.32,rx-.44)],
            "hedge",32,ry/rx)
    g.lathe(x,y,[(.32,rx-.42),(.47,rx-.45)],key,32,ry/rx)
    for a in np.linspace(0,np.pi*2,16,endpoint=False):
        px=x+rx*.67*np.cos(a)
        py=y+ry*.64*np.sin(a)
        g.lathe(px,py,[(.40,.20),(.55,.27),(.63,.15)],
                "roses" if key=="roses" else "lavender",8)
        if key=="roses":
            g.lathe(px+.07,py-.06,[(.60,.055),(.68,.13),(.71,.08)],"blush",7,lobes=.05)


def boxwood_scroll(g, x, y, sx, sy):
    # Pair of curling boxwood scrolls forming the point of each parterre.
    a=np.linspace(-.52*np.pi,1.34*np.pi,24)
    radius=np.linspace(1.35,.18,len(a))
    curve=np.column_stack((x+sx*radius*np.cos(a),y+sy*radius*np.sin(a)))
    tangent=np.gradient(curve,axis=0)
    tangent/=np.linalg.norm(tangent,axis=1)[:,None]
    normal=np.column_stack((-tangent[:,1],tangent[:,0]))
    rails=[np.column_stack((curve+t*normal,np.full(len(curve),h))) for t,h in
           [(-.22,.01),(-.22,.21),(-.16,.28),(.16,.28),(.22,.21),(.22,.01)]]
    for a,b in zip(rails,rails[1:]):
        corners=np.stack((a[:-1],a[1:],b[1:],b[:-1]),axis=1)
        xyz=corners[:,TRI]
        g.mesh("hedge",xyz,np.broadcast_to(UV[TRI],(*xyz.shape[:-1],2)))


def promenade(g):
    for s in (-1,1):
        for t in (-1,1):
            for k in (-1,1):
                boxwood_scroll(g,s*29+k*1.35,t*10.35,k,t)
                boxwood_scroll(g,s*10.6+k*1.35,t*8.85,k,-t)
                boxwood_scroll(g,s*29+k*3.7,t*28.38,k,t)
            # Sandstone garden bench on the outer canal bank. A shaped bronze
            # lamp has a real glazed lantern body and gilded crown.
            x,y=s*22.15,t*11.4
            for yy in (y-1.03,y+1.03):
                g.lathe(x,yy,[(0,.37),(.13,.37),(.19,.23),(.42,.19),(.5,.32)],"limestone",12)
            g.box(x,y,.5,.82,3.30,.18,"marble")
            g.box(x+s*.31,y,.69,.17,3.08,.44,"marble")
            x,y=s*22.4,t*15.25
            g.lathe(x,y,[(0,.29),(.14,.34),(.23,.23),(.45,.18),(.55,.106),
                         (2.71,.077),(2.8,.18),(2.91,.26)],"bronze",12)
            g.lathe(x,y,[(2.90,.21),(3.48,.32)],"marble",6)
            g.lathe(x,y,[(3.47,.36),(3.57,.34),(3.77,.11),(3.84,.05)],"gilt",6)
            for a in np.arange(6)*np.pi/3:
                dx,dy=np.cos(a),np.sin(a)
                g.tube([(x+.21*dx,y+.21*dy,2.90),(x+.32*dx,y+.32*dy,3.48)],.028,"bronze",5)


def water_lilies(g, x, y, angle, flower):
    # Asymmetric notched leaves and a few pointed petals float just above the
    # water. Their heights stay inside the original stone coping profile.
    ca,sa=np.cos(angle),np.sin(angle)
    for dx,dy,r,heading in [(0,0,.31,.2),(.42,.21,.26,1.6),(-.32,.35,.22,3.2),
                            (.23,-.41,.27,4.3),(-.53,-.20,.20,2.5)]:
        pos=np.array([x+ca*dx-sa*dy,y+sa*dx+ca*dy])
        a=np.linspace(.19,2*np.pi-.19,23)+heading+angle
        outline=pos+r*np.column_stack((np.cos(a),.91*np.sin(a)))
        rim=np.column_stack((outline,.272+.006*np.cos(3*a)))
        center=np.tile([*pos,.259],(len(a)-1,1))
        mesh=np.stack((center,rim[:-1],rim[1:]),axis=1)
        uv=.5+(mesh[:,:,:2]-pos)/(r*2.2)
        g.mesh("hedge",mesh,uv)
    center=np.array([x+.04,y+.04])
    for offset,radius,key in [(0,.155,flower),(.45,.10,"marble")]:
        for a in np.arange(8)*np.pi/4+angle+offset:
            along=np.array([np.cos(a),np.sin(a)])
            across=np.array([-along[1],along[0]])
            root=center+along*.025
            mid=center+along*radius*.60
            tip=center+along*radius
            g.quad(key,[(*root,.287),(*(mid-across*.043),.301),(*tip,.332),
                        (*(mid+across*.043),.301)])
    g.lathe(*center,[(.287,.034),(.312,.041),(.326,.024)],"gilt",10)


def basins_and_planting(g):
    for s in (-1,1):
        for t in (-1,1):
            flowerbed(g,s*29,t*6.1,3.45,2.8,"roses")
            flowerbed(g,s*28.5,t*25.3,5.4,2.9,"lavender")
            flowerbed(g,s*10.6,t*12.15,3.25,2.35,"lavender" if s*t>0 else "roses")
            for xx,yy,h,shape in [(34,7,4.7,"spire"),(34,14.7,4.2,"round"),
                                  (26.8,8.4,3.1,"spire"),(22.9,25.9,5.25,"spire"),
                                  (35,25.5,5.7,"spire"),(13.0,14.55,3.9,"round")]:
                # Spawn protection walls occupy x=34 at y±7.
                if xx!=34 or yy!=7:
                    topiary(g,s*xx,t*yy,h,shape)
            for xx in (8.9,14.4,39.4,45.0):
                topiary(g,s*xx,t*29.2,4.7+(xx%3),"spire" if xx<40 else "round")
            for yy in (10.1,22.4):
                topiary(g,s*45.7,t*yy,5.5,"spire")
        # Lily pools terminate the long cross-axis without cutting its bridges.
        yy=s*24.3
        g.lathe(0,yy,[(0,6.40),(.18,6.55),(.32,6.50),(.34,6.23),(.10,6.13)],
                "limestone",52,.36,tiled_bed=True)
        g.disc_water(0,yy,.25,6.22,2.21)
        for x,y,angle,flower in [(-3.8,.46,.34,"blush"),(.85,-1.05,2.30,"marble"),(3.68,.29,4.1,"blush")]:
            water_lilies(g,s*x,yy+s*y,angle if s>0 else angle+np.pi,flower)
        for xx in (-7.8,7.8):
            plinth(g,xx,yy,0,1.38,.66)
            topiary(g,xx,yy,3.2,"round",.66)


def hip_roof(g,x,y,z,w,d,rise,shrink):
    low=rect(x-w/2,y-d/2,x+w/2,y+d/2,z)
    high=rect(x-w/2+shrink,y-d/2+shrink,x+w/2-shrink,y+d/2-shrink,z+rise)
    for i in range(4):
        j=(i+1)%4
        g.quad("copper",[low[i],low[j],high[j],high[i]],tile=True)
        g.tube([low[i],high[i]],.07,"gilt",5)
    g.quad("copper",high,tile=True)
    g.box(x,y,z+rise,w-2*shrink+.13,d-2*shrink+.13,.14,"marble")


def garden_gate(g,s):
    # A deep loggia has a fully closed screen toward the terrace, protected
    # seats behind it and generous open ends. The roof is cut away on the chart.
    x=s*34
    g.box(x,0,0,.72,19.2,3.8,"limestone",True)
    for z,h,w in [(0,.30,1.0),(2.94,.14,.85),(3.70,.28,1.04)]:
        g.box(x,0,z,w,19.55,h,"marble")
    for yy in (-9,-5.8,0,5.8,9):
        g.box(x,yy,.30,.91,.56,3.56,"marble")
    for sign in (-1,1):
        face=x+sign*.51
        p=[(face,-1.37,.56),(face,1.37,.56),(face,1.37,3.28),(face,-1.37,3.28)]
        g.quad("sun" if s<0 else "shell",p if sign>0 else p[::-1])
    for xx in (36.4,45.3):
        for yy in (-10,10):
            plinth(g,s*xx,yy,0,1.0,.52)
            g.lathe(s*xx,yy,[(.52,.37),(.68,.40),(.80,.30),(3.84,.235),
                              (4.02,.40),(4.22,.43)],"marble",16)
    g.cutaway=True
    g.box(s*40,0,4.20,12.8,21.4,.35,"marble")
    hip_roof(g,s*40,0,4.55,12.9,21.55,2.48,2.25)
    for yy in (-7.75,0,7.75):
        g.lathe(s*40,yy,[(7.16,.23),(7.4,.17),(7.65,.26),(8.15,.03)],"gilt",12)
    g.cutaway=False


def arch_window(g,x,y,z,w,h):
    # Tall French window with a separate arched stone archivolt and fanlight.
    r=w/2
    g.box(x,y,z,w,.24,h-r,"window")
    angles=np.linspace(0,np.pi,13)
    ring=np.column_stack((x+r*np.cos(angles),np.full_like(angles,y-.14),z+h-r+r*np.sin(angles)))
    center=np.tile([x,y-.14,z+h-r],(12,1))
    tri=np.stack((center,ring[:-1],ring[1:]),axis=1)
    uv=np.stack(((tri[:,:,0]-x)/w+.5,1-(tri[:,:,2]-z-h+r)/r),axis=-1)
    g.mesh("window",tri,uv)
    g.tube(ring+[0,-.02,0],.13,"marble",6)
    for a in np.linspace(.18,np.pi-.18,7):
        g.tube([(x,y-.165,z+h-r),(x+r*np.cos(a),y-.165,z+h-r+r*np.sin(a))],.033,"bronze",5)
    for sign in (-1,1):
        g.box(x+sign*(r+.035),y-.10,z,.19,.27,h-r,"marble")
    g.box(x,y-.08,z-.13,w+.52,.62,.18,"marble")


def palace(g):
    # North-side orangery: long symmetrical glazed wings, paired pilasters,
    # projecting end pavilions and a raised central copper mansard.
    for x,w,depth,h in [(0,15,9.8,9.35),(-32.0,10.2,7.6,7.8),(32.0,10.2,7.6,7.8),
                         (-17.4,19.8,6.25,6.5),(17.4,19.8,6.25,6.5)]:
        y=35.35
        front=y-depth/2
        g.box(x,y,-.1,w,depth,h+.1,"limestone",True)
        for elev,thick,over in [(.2,.32,.4),(1.04,.16,.24),(h-.55,.17,.29),(h-.12,.26,.62)]:
            g.box(x,y,elev,w+over,depth+over,thick,"marble")
        hip_roof(g,x,y,h+.16,w+.68,depth+.70,2.7 if h>7 else 1.52,1.40)
        bays=3 if w<17 else 5
        for off in np.linspace(-w*.34,w*.34,bays):
            arch_window(g,x+off,front-.18,1.32,min(2.03,w/bays*.66),min(h-2.2,4.6))
        for off in (-w*.47,w*.47):
            g.box(x+off,front-.19,.38,.48,.47,h-.59,"marble")
            g.lathe(x+off,front,[(h+.16,.31),(h+.37,.4),(h+.48,.23),(h+.88,.29),(h+1.05,.03)],"gilt",12)
    # A clock-like carved oculus silhouettes the centre of the orangery.
    for rx,r,key in [(1.14,.16,"marble"),(.91,.10,"gilt")]:
        a=np.linspace(0,2*np.pi,37)
        g.tube(np.column_stack((rx*np.cos(a),np.full_like(a,30.32),7.65+rx*np.sin(a))),r,key,8)
    for i in range(8):
        a=i*np.pi/4
        g.tube([(0,30.33,7.65),(.84*np.cos(a),30.33,7.65+.84*np.sin(a))],.052,"gilt",6)


def perimeter(g):
    for s in (-1,1):
        g.box(s*47.85,0,-.06,.55,64,3.4,"limestone",True)
        g.box(s*47.85,0,3.31,.78,64,.23,"marble")
        for y in np.arange(-30,31,6):
            plinth(g,s*47.82,y,0,.94,3.8)
        g.box(0,s*31.88,-.06,96,.52,2.96,"limestone",True)
        g.box(0,s*31.88,2.86,96,.73,.22,"marble")
        for x in np.arange(-45,46,6):
            plinth(g,x,s*31.88,0,.90,3.24)
            g.lathe(x,s*31.88,[(3.24,.23),(3.34,.20),(3.52,.30),(3.68,.25),(3.8,.04)],"marble",10)
    for s in (-1,1):
        for yy in (-25,-16,16,25):
            topiary(g,s*50,yy,7.5,"round")
    for x in np.arange(-48,49,4):
        topiary(g,x,-36.1-(x%7)*.31,5.8+(x%9)*.29,
                "spire" if int(x)%12==0 else "round")


def plan(g):
    size=960
    scale=size/(2*GRID)
    def pixels(xy):
        return ((np.asarray(xy)[...,:2]*[1,-1]+GRID)*scale).round().astype(int)
    def polygon(draw,pts,color):
        draw.polygon([tuple(v) for v in pixels(pts)],fill=color)
    mask=Image.new("L",(size,size),0)
    walk=ImageDraw.Draw(mask)
    polygon(walk,rect(-48,-32,48,32,0),255)
    # The nav graph takes dry crossings. Players can also wade through the
    # shallow bed, while flat high terrain and its access ramps have nav cells.
    for s in (-1,1):
        for lo,hi in [(-27,-21.7),(-16.3,-3.8),(3.8,16.3),(21.7,27)]:
            polygon(walk,rect(s*16,lo,s*20.25,hi,0),0)
    chart=Image.new("RGB",(size,size),"#384f49")
    draw=ImageDraw.Draw(chart)
    polygon(draw,rect(-48,-32,48,32,0),"#d4c4a3")
    faces=[]
    for key,batch,cutaway,is_floor in g.parts:
        if cutaway:
            continue
        for tri in batch:
            centroid=tri[:,:3].mean(axis=0)
            if abs(centroid[0])>48.1 or abs(centroid[1])>32.1:
                continue
            if tri[0,7]>.22:
                faces.append((centroid[2],key,tri[:,:2]))
        if is_floor or key in ("gravel","waterbed","spray"):
            continue
        for tri in batch:
            centroid=tri[:,:3].mean(axis=0)
            if abs(centroid[0])<7.05 and abs(centroid[1])<7.05:
                surface=2.7
            elif 7.<abs(centroid[0])<16 and abs(centroid[1])<3.8:
                surface=(16-abs(centroid[0]))*.3
            else:
                surface=0.
            # Exclude solids intersecting the runner band. A horizontal upper
            # roof or the large top of the centre deck must not close its lane.
            tz=tri[:,2]
            if tz.max()>surface+.34 and tz.min()<surface+1.55:
                polygon(walk,tri[:,:2],0)
    for tri in g.water:
        faces.append((np.asarray(tri)[:,2].mean()+.003,"water",np.asarray(tri)[:,:2]))
    palette={**COLORS,"water":"#8bb6bf","roses":"#a17376"}
    for _,key,points in sorted(faces,key=lambda f:f[0]):
        polygon(draw,points,palette[key])
    for s,tint in ((-1,"#b67473"),(1,"#608b98")):
        polygon(draw,rect(s*34.55,-9.4,s*46.2,9.4,0),tint)
    clearance=ndimage.distance_transform_edt(np.asarray(mask)>0)>.49*scale
    row,col=np.indices((GRID,GRID))
    cells=clearance[((row+.5)*size/GRID).astype(int),((col+.5)*size/GRID).astype(int)]
    cells &= cells[:,::-1].copy()
    labels,_=ndimage.label(cells)
    home=labels[(GRID-1)//2,(GRID-39)//2]
    if not home:
        raise ValueError("Home pavilion disconnected")
    cells=np.where(labels==home,2,0).astype("u1")
    for s in (-1,1):
        for x in (39,43):
            for y in (1,-3,5,-7,9):
                assert cells[(GRID-y)//2,(GRID+s*x)//2], (s*x,y)
    return chart,cells


def build():
    atlas=Finishes()
    g=Garden(atlas)
    landscape(g)
    fountain(g)
    basins_and_planting(g)
    promenade(g)
    garden_rooms(g)
    for side in (-1,1):
        garden_gate(g,side)
    perimeter(g)
    palace(g)
    chart,cells=plan(g)
    ground=np.concatenate(g.floor)
    solids=np.concatenate([v for key,v,_,floor in g.parts if not floor and key!="spray"])
    jets=np.concatenate([v[:,:,:3] for key,v,_,_ in g.parts if key=="spray"]).astype("<f4")
    contacts=ground.copy()
    contacts[:,:,3]=-2
    (OUT/"Facades").mkdir(parents=True,exist_ok=True)
    atlas.image.save(OUT/"Facades/Kannai_0.jpg",quality=94,subsampling=0)
    with (OUT/"district.mesh").open("wb") as f:
        batches=[contacts,*([EMPTY]*8),solids,ground]
        f.write(struct.pack("<4sI",b"MW04",len(batches)))
        for b in batches:
            assert np.isfinite(b).all() and len(b)*3<=1_000_000
            f.write(struct.pack("<I",len(b)*3))
            f.write(b.tobytes())
    elev=np.zeros((GRID,GRID),"<f4")
    for i,j in np.ndindex(elev.shape):
        x,y=abs(2*j+1-GRID),abs(GRID-2*i-1)
        if x<7 and y<7:
            elev[i,j]=2.7
        elif x<16 and y<3.8:
            elev[i,j]=min(2.7,(16-x)*.3)
    (OUT/"district.nav").write_bytes(struct.pack("<4sI",b"MWN3",GRID)+cells.tobytes()+elev.tobytes())
    water=np.asarray(g.water,"<f4")
    (OUT/"water.mesh").write_bytes(struct.pack("<4sI",b"MWW1",water.size//3)+water.tobytes())
    (OUT/"fountain-jets.mesh").write_bytes(struct.pack("<4sI",b"MWW1",jets.size//3)+jets.tobytes())
    chart.save(OUT/"chart.png")
    # Render the selector from the same actual geometry, using waterbed as
    # a stand-in for the runtime's animated translucent water shader.
    water_uv=np.tile([.52,.47],(len(water),3,1))
    g.mesh("spray",water,water_uv)
    preview_parts=[b for _,b,_,_ in g.parts if b[:,:,1].mean()>-30.9]
    preview=render_overview(np.concatenate(preview_parts),EMPTY,atlas.image,Image.new("RGB",(64,64)),(1040,480))
    selector=Image.new("RGB",(1280,720),"#1d272d")
    selector.paste(preview.resize((350,162),Image.Resampling.LANCZOS),(74,75))
    selector.paste(chart.resize((584,584),Image.Resampling.LANCZOS),(574,72))
    selector.save(OUT/"selector.png")
    (OUT/"district.json").write_text(json.dumps({"name":"泉の宮廷庭園","playable_metres":[96,64],
        "survey_texture_indices":[0,0]},ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
    print(f"Fountain Garden: {len(solids)} solid, {len(ground)} ground, {len(water)} pool and "
          f"{len(jets)} fountain jet triangles; "
          f"{np.count_nonzero(cells)} connected nav cells")


if __name__=="__main__":
    build()
