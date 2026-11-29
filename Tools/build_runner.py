"""Build the two self-contained glTF assets from the original Mapwar character design."""
# /// script
# dependencies = ["numpy", "pillow", "scipy"]
# ///
from io import BytesIO
import json
import math
from pathlib import Path
import struct

import numpy as np
from PIL import Image
from scipy.ndimage import distance_transform_edt, map_coordinates

from runner_face import build_head
from CharacterMesh.publish import write_playable


ART = Path(__file__).resolve().parents[1] / "Content/District/FPS"
UNIT = .00254
SIZE = 2048
SWATCH = {"ink": "#222632", "carbon": "#363947", "edge": "#5a626a", "cream": "#ede3c9",
          "mint": "#59f4cf", "teal": "#167c83", "navy": "#28283b", "aqua": "#316763",
          "orange": "#f79a47", "palm": "#42434e", "shine": "#fff9da"}


def point(x, row, depth=0):
    return np.array([(x - 178) * UNIT, (688 - row) * UNIT, depth * UNIT])


def source_views():
    sheet = Image.open(ART / "runner-turnaround.png").convert("RGBA")
    result = []
    for i in range(3):
        bounds = (round(i * sheet.width / 4), 0, round((i + 1) * sheet.width / 4), sheet.height)
        pixels = np.asarray(sheet.crop(bounds).resize((525, 1050), Image.Resampling.LANCZOS))
        indices = distance_transform_edt(pixels[:, :, 3] < 160, return_distances=False, return_indices=True)
        result.append(pixels[indices[0], indices[1], :3])
    return result


def sample(image, x, y):
    coords = np.array(np.broadcast_arrays(y * 1.5, x * 1.5))
    return np.stack([map_coordinates(image[:, :, i], coords, order=1, mode="nearest")
                     for i in range(3)], axis=-1).astype(float)


class Model:
    def __init__(self, views=None):
        self.views = views
        self.image = Image.new("RGB", (SIZE, SIZE) if views else (64, 64))
        self.uv_size = self.image.size
        self.head_lighting = []
        self.palette = {}
        for i, (key, value) in enumerate(SWATCH.items()):
            self.image.paste(value, (i * 5, 0, i * 5 + 5, 6))
            self.palette[key] = ((i * 5 + 2.5) / self.image.width, 3 / self.image.height)
        self.vertices, self.uv, self.joints, self.weights, self.faces = [], [], [], [], []
        self.triangle_ranges = {}
        self.bones, self.parents, self.pivots = [], [], []
        self.row = 12

    def bone(self, name, parent, location):
        self.bones.append(name)
        self.parents.append(self.bones.index(parent) if parent else -1)
        self.pivots.append(np.asarray(location))

    def vertex(self, pos, uv, weights):
        bones = [(self.bones.index(k), v) for k, v in weights.items() if v > 0]
        self.vertices.append(pos)
        self.uv.append(uv)
        self.joints.append(([b for b, w in bones] + [0] * 4)[:4])
        self.weights.append(([w for b, w in bones] + [0.] * 4)[:4])
        return len(self.vertices) - 1

    def rings(self, rings, uvs, weights, reverse=False, cap_bottom=True):
        n = len(rings[0]) - 1
        rows = [[self.vertex(p, uv, w) for p, uv in zip(section, tex)]
                for section, tex, w in zip(rings, uvs, weights)]
        for a, b in zip(rows, rows[1:]):
            for i in range(n):
                self.faces.extend([(a[i], b[i], a[i+1]), (a[i+1], b[i], b[i+1])])
        caps = [(0, True), (-1, False)] if cap_bottom else [(0, True)]
        for row, flip in caps:
            centre = self.vertex(np.mean(rings[row][:-1], axis=0), uvs[row][n//2], weights[row])
            for i in range(n):
                a, b = rows[row][i:i+2]
                self.faces.append((centre, a, b) if flip else (centre, b, a))
        if reverse:
            count = n*(2*(len(rings)-1)+len(caps))
            self.faces[-count:] = [(a,c,b) for a,b,c in self.faces[-count:]]

    def garment(self, profile, weights, tex_front, tex_back, side=None, width=800, height=172, n=40,
                outline=None, relief=None, column=2, start_row=None, cap_bottom=True):
        # Each section is (art row, centre x, width radius, centre depth, depth radius).
        data = np.array(profile, dtype=float)
        y = data[:, 0]
        angle = np.linspace(-math.pi, math.pi, n+1)
        sin, cos = np.sin(angle), np.cos(angle)
        rows = [np.full(n+1,row) if outline is None else y[0]+(row-y[0])*(outline(angle)-y[0])/(y[-1]-y[0]) for row in y]
        rings=[]
        for band in rows:
            cx,rx,z,rz=[np.interp(band,y,data[:,i]) for i in range(1,5)]
            surface_z=z+rz*cos
            if relief: surface_z+=relief(band,sin,cos)
            rings.append([point(x,h,d) for x,h,d in zip(cx+rx*sin,band,surface_z)])
        start = self.row if start_row is None else start_row
        if start_row is None: self.row += height+5
        assert self.row < SIZE
        screen_y = np.linspace(y[0], y[-1], height)[:,None]
        a = np.linspace(-math.pi, math.pi, width)[None,:]
        s, c = np.sin(a), np.cos(a)
        def project(view, mapping, direction):
            mids, radii = np.array([mapping(i) for i in range(len(y))]).T
            x = np.interp(screen_y,y,mids) + direction*np.interp(screen_y,y,radii)*s
            return sample(self.views[view], x, screen_y)
        front = project(0,tex_front,1)
        back = project(2,tex_back,-1)
        fade = np.clip((c+.13)/.26,0,1)[:,:,None]
        pixels = front*fade + back*(1-fade)
        if side:
            mids,radii = np.array([side(i) for i in range(len(y))]).T
            x = np.interp(screen_y,y,mids)-np.interp(screen_y,y,radii)*c
            profile_color = sample(self.views[1],x,screen_y)
            side_mix = np.clip((.76-np.abs(c))/.36,0,1)[:,:,None]
            pixels = pixels*(1-side_mix)+profile_color*side_mix
        tile = Image.fromarray(np.uint8(np.clip(pixels,0,255)))
        self.image.paste(tile,(column,start))
        # Guard texels for bilinear sampling at the ends of each island.
        self.image.paste(tile.crop((0,0,width,1)),(column,start-1))
        self.image.paste(tile.crop((0,height-1,width,height)),(column,start+height))
        self.image.paste(tile.crop((0,0,1,height)).resize((2,height)),(column-2,start))
        self.image.paste(tile.crop((width-1,0,width,height)).resize((2,height)),(column+width,start))
        u = (column+.5 + np.arange(n+1)*(width-1)/n)/SIZE
        v = (start+.5 + (np.array(rows)-y[0])/(y[-1]-y[0])*(height-1))/SIZE
        self.rings(rings,[list(zip(u,k)) for k in v],[weights(k) for k in y],cap_bottom=cap_bottom)

    def tube(self, centers, widths, depths, color, bone, axis="vertical", sides=16):
        uv = self.palette[color]
        a = np.linspace(-math.pi,math.pi,sides+1)
        basis = {"vertical": ((1,0,0),(0,0,1)), "forward": ((1,0,0),(0,1,0)),
                 "lateral": ((0,1,0),(0,0,1))}[axis]
        rings = [[np.array(p)+np.array(basis[0])*w*np.sin(t)+np.array(basis[1])*d*np.cos(t)
                  for t in a] for p,w,d in zip(centers,widths,depths)]
        travel = np.array(centers[-1])-np.array(centers[0])
        flip = np.dot(travel,np.cross(*map(np.array,basis))) < 0
        self.rings(rings,[[uv]*(sides+1)]*len(rings),[{bone:1}]*len(rings),flip)

    def export(self, filename, clips=()):
        pos = np.array(self.vertices)
        indices = np.array(self.faces)
        normal = np.zeros(pos.shape)
        faces = np.cross(pos[indices[:,1]]-pos[indices[:,0]], pos[indices[:,2]]-pos[indices[:,0]])
        for i in range(3):
            np.add.at(normal,indices[:,i],faces)
        # Weld normals across UV seams without welding disconnected geometry.
        _, groups = np.unique(np.round(pos,6),axis=0,return_inverse=True)
        sums = np.zeros((max(groups)+1,3))
        np.add.at(sums,groups,normal)
        normal = sums[groups]
        normal /= np.maximum(np.linalg.norm(normal,axis=1,keepdims=True),1e-10)
        nodes = []
        for i, name in enumerate(self.bones):
            p = self.parents[i]
            origin = self.pivots[i] - (self.pivots[p] if p >= 0 else 0)
            nodes.append({"name":name,"translation":origin.tolist()})
            if p>=0:
                nodes[p].setdefault("children",[]).append(i)
        nodes.append({"name":filename,"mesh":0,"skin":0})
        doc = {"asset":{"version":"2.0","generator":"Mapwar character studio"}, "scene":0,
               "scenes":[{"nodes":[0,len(nodes)-1]}],"nodes":nodes,"accessors":[],"bufferViews":[]}
        binary = bytearray()
        def view(raw):
            binary.extend(bytes((-len(binary))%4))
            doc["bufferViews"].append({"buffer":0,"byteOffset":len(binary),"byteLength":len(raw)})
            binary.extend(raw)
            return len(doc["bufferViews"])-1
        def accessor(values, kind, component=5126, bounds=False):
            arr = np.asarray(values,dtype={5126:"<f4",5123:"<u2",5121:"u1"}[component])
            entry = {"bufferView":view(arr.tobytes()),"componentType":component,"count":len(arr),"type":kind}
            if bounds:
                entry.update(min=np.atleast_1d(arr.min(axis=0)).tolist(),max=np.atleast_1d(arr.max(axis=0)).tolist())
            doc["accessors"].append(entry)
            return len(doc["accessors"])-1
        uv = np.asarray(self.uv) * (np.array(self.uv_size) / self.image.size)
        prim = {"attributes":{"POSITION":accessor(pos,"VEC3",bounds=True),"NORMAL":accessor(normal,"VEC3"),
                "TEXCOORD_0":accessor(uv,"VEC2"),"JOINTS_0":accessor(self.joints,"VEC4",5121),
                "WEIGHTS_0":accessor(self.weights,"VEC4")},"indices":accessor(indices.ravel(),"SCALAR",5123),"material":0}
        if len(self.head_lighting):
            lighting = np.empty((len(pos), 3))
            lighting[:] = (0., 0., .5)
            lighting[:len(self.head_lighting)] = self.head_lighting
            prim["attributes"]["_MAPWAR_LIGHTING"] = accessor(lighting, "VEC3")
        inv = np.tile(np.eye(4),(len(self.bones),1,1))
        inv[:,3,:3]=-np.array(self.pivots)
        doc["skins"]=[{"name":"Runner rig","joints":list(range(len(self.bones))),"inverseBindMatrices":accessor(inv,"MAT4"),"skeleton":0}]
        doc["meshes"]=[{"name":filename,"primitives":[prim]}]
        if self.triangle_ranges:
            doc["meshes"][0]["extras"] = {"triangleRanges": self.triangle_ranges}
        image = BytesIO()
        self.image.save(image,format="PNG",optimize=True)
        doc["images"]=[{"bufferView":view(image.getvalue()),"mimeType":"image/png"}]
        doc["textures"]=[{"source":0}]
        doc["materials"]=[{"name":"Hand-painted albedo","pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicFactor":0,"roughnessFactor":.83}}]
        for name, samples in clips:
            clip={"name":name,"samplers":[],"channels":[]}
            time=accessor([t for t,_,_ in samples],"SCALAR",bounds=True)
            for j,bone in enumerate(self.bones):
                degrees=np.array([angles.get(bone,0.) for _,angles,_ in samples])
                if not np.any(degrees): continue
                rad=np.radians(degrees)*.5
                quaternion=np.stack((np.sin(rad),np.zeros(len(rad)),np.zeros(len(rad)),np.cos(rad)),axis=1)
                clip["channels"].append({"sampler":len(clip["samplers"]),"target":{"node":j,"path":"rotation"}})
                clip["samplers"].append({"input":time,"output":accessor(quaternion,"VEC4")})
            translation=[(self.pivots[0]+[0,y,0]).tolist() for _,_,y in samples]
            clip["channels"].append({"sampler":len(clip["samplers"]),"target":{"node":0,"path":"translation"}})
            clip["samplers"].append({"input":time,"output":accessor(translation,"VEC3")})
            doc.setdefault("animations",[]).append(clip)
        binary.extend(bytes((-len(binary))%4))
        doc["buffers"]=[{"byteLength":len(binary)}]
        header=json.dumps(doc,separators=(",",":")).encode()
        header+=b" "*((-len(header))%4)
        glb=struct.pack("<4sIIII",b"glTF",2,28+len(header)+len(binary),len(header),0x4e4f534a)
        payload=glb+header+struct.pack("<I4s",len(binary),b"BIN\0")+binary
        destination=ART/(filename+".glb")
        if filename=="runner":
            write_playable(destination,payload,filename)
        else:
            destination.write_bytes(payload)


def pulse_joint(model, origin, bone, scale=1):
    model.bone("Pulse", bone, origin + scale*np.array([0, 0, .17]))


def pulse(model, origin, bone, scale=1):
    # A rounded ivory shell, an inset graphite spine and luminous mint emitter bands.
    def shell(color, sections, cx=0, cy=0):
        centers = [origin + scale*np.array([cx,cy,z]) for z,w,h in sections]
        model.tube(centers,[w*scale for z,w,h in sections],[h*scale for z,w,h in sections],color,bone,"forward",12)
    shell("carbon",[(-.113,.026,.031),(-.09,.034,.040),(.138,.030,.035),(.164,.024,.028)])
    shell("cream",[(-.088,.033,.035),(-.073,.038,.040),(.095,.035,.036),(.113,.029,.031)])
    shell("ink",[(-.080,.021,.006),(-.067,.024,.009),(.083,.019,.008),(.102,.014,.004)],cy=.035)
    shell("edge",[(-.094,.020,.006),(-.086,.026,.008),(-.049,.021,.007)],cy=.035)
    shell("aqua",[(-.088,.015,.003),(-.055,.014,.003)],cy=.042)
    for z in [-.081,-.072,-.063]:
        shell("mint",[(z,.011,.0016),(z+.003,.011,.0016)],cy=.045)
    shell("edge",[(-.116,.024,.025),(-.113,.027,.029),(-.107,.028,.029)])
    shell("ink",[(-.118,.020,.020),(-.115,.021,.022)])
    shell("teal",[(-.119,.012,.010),(-.117,.013,.012)],cy=.002)
    shell("mint",[(-.120,.005,.003),(-.119,.006,.004)],cy=.002)
    for side in (-1,1):
        shell("teal",[(-.045,.003,.007),(-.035,.004,.009),(.078,.003,.006)],side*.035,.001)
        shell("mint",[(-.035,.002,.003),(.070,.002,.003)],side*.038,.002)
        shell("orange",[(-.070,.004,.006),(-.052,.005,.006)],side*.034,-.018)
    for z,col,w in [(.112,"ink",.032),(.124,"mint",.032),(.131,"carbon",.033),(.146,"mint",.030),(.153,"ink",.030)]:
        shell(col,[(z,w,.033),(z+.008,w,.033)])
    shell("aqua",[(.162,.020,.022),(.166,.017,.019)])
    shell("mint",[(.166,.011,.014),(.168,.010,.012)])
    model.tube([origin+scale*np.array([0,-.021,-.056]),origin+scale*np.array([0,-.108,-.081])],
               [scale*.024,scale*.020],[scale*.028,scale*.022],"carbon",bone)


def glove_digits(model, side, suffix):
    wrist = point(178+side*74,338,3)
    angles = np.linspace(-math.pi,math.pi,13)
    for digit, depth, distance in [('Index',.020,.059),('Middle',.006,.067),
                                   ('Ring',-.010,.060),('Little',-.023,.050),('Thumb',.024,.070)]:
        thumb = digit=='Thumb'
        base = wrist+np.array([side*(.002 if thumb else .006),-.030 if thumb else -.066,depth])
        direction = np.array([-side*.35,-.52,.78]) if thumb else np.array([side*.08,-1.,.07])
        direction /= np.linalg.norm(direction)
        parent = 'Hand'+suffix
        joints = []
        for label, fraction in zip(('1','2','3','Tip'),(0,.46,.77,1)):
            name = digit+label+suffix
            model.bone(name,parent,base+direction*distance*fraction)
            joints.append(name)
            parent = name
        rings, paint, weights = [], [], []
        across = np.cross(direction,[1.,0.,0.]); across /= np.linalg.norm(across)
        normal = np.cross(across,direction)
        for fraction, radius, blend in [(0,.008,{joints[0]:1}),(.28,.008,{joints[0]:1}),
                (.46,.008,{joints[0]:.5,joints[1]:.5}),(.63,.0075,{joints[1]:1}),
                (.77,.007,{joints[1]:.5,joints[2]:.5}),(.91,.0065,{joints[2]:1}),
                (1,.003,{joints[2]:1})]:
            center=base+direction*distance*fraction
            rings.append([center+radius*(np.cos(a)*normal+np.sin(a)*across) for a in angles])
            paint.append([model.palette['palm' if fraction<.77 else 'carbon']]*len(angles))
            weights.append(blend)
        model.rings(rings,paint,weights,reverse=True)

def build_runner():
    m = Model(source_views())
    def bone(name,parent,x,row,z=0): m.bone(name,parent,point(x,row,z))
    bone("Pelvis",None,178,347)
    bone("Chest","Pelvis",178,301)
    bone("Head","Chest",178,132)
    for sign,suffix in [(-1,"R"),(1,"L")]:
        for name,parent,dist,row,z in [("Thigh","Pelvis",32,351,0),("Shin","Thigh",43,477,3),
                ("Foot","Shin",54,627,0),("Arm","Chest",56,166,0),("Forearm","Arm",70,247,1),("Hand","Forearm",74,338,3)]:
            bone(name+suffix,parent if parent in ("Pelvis","Chest") else parent+suffix,178+sign*dist,row,z)
    def solid(name): return lambda y:{name:1}
    def joint(y,one,two,centre,radius):
        w=float(np.clip((y-centre+radius)/(2*radius),0,1))
        return {one:1-w,two:w}
    def surface(rows,weights,back_x,front=None,back=None,**kw):
        m.garment(rows,weights,front or (lambda i:(rows[i][1],rows[i][2])),
                  back or (lambda i:(back_x-(rows[i][1]-178),rows[i][2])),**kw)
    marker_origin = point(104,352,32)
    pulse_joint(m,marker_origin,"HandR",.95)
    build_head(m)
    original=m.views
    jacket=[(128,179,16,-11,20),(134,179,46,-10,32),(146,179,58,-7,38),(160,179,63,-3,39),
            (176,179,54,0,41),(197,179,50,1,43),(220,179,46,1,42),(245,179,42,0,35),
            (257,179,43,-1,34),(277,179,46,0,35),(294,179,50,0,37),(311,179,57,0,41),
            (332,179,65,0,44),(339,179,64,0,42)]
    def clean_jacket(view,centre,restore_right):
        color=view.copy()
        yy,xx=np.indices(color.shape[:2])
        x=xx/1.5
        y=yy/1.5
        patch=(np.clip((y-261)/12,0,1)*np.clip((315-y)/13,0,1)*
               np.clip(((x-centre) if restore_right else (centre-x))/12,0,1))[:,:,None]
        mirrored=view[yy,np.clip(np.rint(centre*3-xx).astype(int),0,color.shape[1]-1)]
        return np.uint8(color*(1-patch)+mirrored*patch)
    m.views=[clean_jacket(original[0],180,True),original[1],clean_jacket(original[2],171,False)]
    surface(jacket,lambda y:joint(y,"Chest","Pelvis",294,45),171,height=332,width=1024)
    m.views=original
    hips=[(325,178,56,0,36),(338,178,62,0,40),(349,178,63,0,41),(358,178,61,0,40),(370,178,52,-1,34)]
    surface(hips,solid("Pelvis"),172,height=74,width=600)
    for s,suf in [(-1,"R"),(1,"L")]:
        leg=[(341,31,30,0,31),(353,32,33,1,35),(371,33,34,0,35),(402,36,33,0,32),
             (431,39,30,2,30),(451,41,27,4,28),(472,43,28,5,29),(482,44,27,6,28),
             (493,45,26,2,25),(508,47,29,0,27),(527,49,26,-2,25),(553,51,23,-3,23),
             (581,53,22,-2,21),(601,54,25,0,24),(615,54,18,0,18),(632,54,15,0,16)]
        rows=[(r,178+s*d,w,z,h) for r,d,w,z,h in leg]
        surface(rows,lambda y:joint(y,"Thigh"+suf,"Shin"+suf,477,23),172,
                front=lambda i:(178+s*(leg[i][1]+(8 if s<0 else -6)),leg[i][2]*.96),
                back=lambda i:(172-s*(leg[i][1]+2),leg[i][2]*.96),height=230,width=544)
        foot=[(623,15,0,16),(637,18,1,22),(647,19,4,29),(655,20,9,36),
              (665,24,14,43),(676,25,16,46),(683,24,16,46),(687,22,15,43)]
        rows=[(r,178+s*54,w,z,h) for r,w,z,h in foot]
        surface(rows,solid("Foot"+suf),172,front=lambda i:((111 if s<0 else 222)+(0 if s<0 else (foot[i][0]-623)*.13),foot[i][1]),
                back=lambda i:((235 if s<0 else 123),foot[i][1]),
                side=lambda i:(174-(foot[i][2]-.5),foot[i][3]),height=105,width=480)
        arm=[(153,48,10,0,13),(162,54,19,0,20),(179,58,22,0,23),(198,62,22,0,23),
             (220,66,19,0,21),(240,69,20,0,21),(250,70,20,1,21),(261,71,19,1,20),
             (276,72,21,1,21),(291,73,19,2,19),(306,74,19,2,19),(324,74,17,3,18),
             (333,74,16,3,16),(342,74,15,3,15),(351,74,13,4,13)]
        # Sample the straight sleeve for both arms, preserving its orange wrist tape and seam.
        rows=[(r,178+s*d,w,z,h) for r,d,w,z,h in arm]
        arm_x=[131,126,119,115,111,105,102,102,98,96,94,92,89,87,86]
        surface(rows,lambda y:joint(y,"Arm"+suf,"Forearm"+suf,247,22),171,
                front=lambda i:(arm_x[i],arm[i][2]*.87),back=lambda i:(344-arm_x[i],arm[i][2]*.88),
                height=164,width=544)
        palm=[(345,11,4,12),(353,10,4,13),(360,8,3,14),(365,5,3,12)]
        rows=[(r,178+s*74,w,z,h) for r,w,z,h in palm]
        surface(rows,solid("Hand"+suf),171,front=lambda i:(84,palm[i][1]*.8),
                back=lambda i:(263,palm[i][1]*.8),height=55,width=240)
        glove_digits(m,s,suf)
    pulse(m,marker_origin,"HandR",.95)
    def stance(c,step,air):
        angles={"Chest":7*c+5*abs(step),"Head":-5*c-3*abs(step)}
        for sign,suf in [(1,"R"),(-1,"L")]:
            thigh=-83*c-35*sign*step-(30 if sign==1 else 15)*air
            shin=152*c+31*max(0,sign*step)+36*air
            angles.update({k+suf:v for k,v in [("Thigh",thigh),("Shin",shin),("Foot",-thigh-shin),
                ("Arm",(-18 if sign>0 else 4)+15*sign*step-18*c),("Forearm",(-33 if sign>0 else -58)-20*c),("Hand",50+38*c-15*sign*step)]})
        drop=UNIT*(126*(1-math.cos(math.radians(83*c)))+150*(1-math.cos(math.radians(69*c))))
        return angles,-drop
    clips=[]
    for name,states in [("Ready",[(0,0,0,0),(1,0,0,0)]),("Run",[(i/12,0,math.sin(i*math.pi/4),0) for i in range(9)]),
                        ("Crouch",[(0,0,0,0),(.22,1,0,0),(1,1,0,0)]),
                        ("Jump",[(0,0,0,0),(.25,0,0,1),(.55,0,0,1),(.75,0,0,0)])]:
        clips.append((name,[(t,*stance(c,step,air)) for t,c,step,air in states]))
    m.export("runner",clips)


def build_marker(character="runner"):
    import sys
    sys.path.insert(0,str(Path(__file__).parent/"MotionLibrary"))
    from first_person import build_marker as bake_marker
    bake_marker(character)

if __name__=="__main__":
    build_runner()
    build_marker("lumen")
    build_marker("nox")
