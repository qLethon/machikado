"""Bake two views of a CC0 tree model and place them at the surveyed street trees."""

import json
import math

import moderngl
import numpy as np
import requests
from lxml import etree
from PIL import Image
from scipy import ndimage


def bake_cards(cache, output, fetch):
    if output.is_file():
        return
    folder = cache / "tree_small_02"
    folder.mkdir(parents=True, exist_ok=True)
    response = requests.get("https://api.polyhaven.com/files/tree_small_02", timeout=25)
    response.raise_for_status()
    asset = response.json()
    spec = asset["gltf"]["1k"]["gltf"]
    model = json.loads(fetch(spec["url"], folder / "tree.gltf").read_bytes())

    def file(name):
        path = folder / name
        path.parent.mkdir(exist_ok=True)
        return fetch(spec["include"][name]["url"], path)

    blob = file(model["buffers"][0]["uri"]).read_bytes()

    def accessor(index):
        data = model["accessors"][index]
        view = model["bufferViews"][data["bufferView"]]
        dtype = {5123: "<u2", 5125: "<u4", 5126: "<f4"}[data["componentType"]]
        channels = {"VEC3": 3, "VEC2": 2, "SCALAR": 1}[data["type"]]
        stride = view.get("byteStride", channels * np.dtype(dtype).itemsize)
        return np.ndarray((data["count"], channels), dtype=dtype, buffer=blob,
                          offset=view.get("byteOffset", 0) + data.get("byteOffset", 0),
                          strides=(stride, np.dtype(dtype).itemsize))

    ctx = moderngl.create_standalone_context()
    shader = ctx.program(vertex_shader="""#version 330
        in vec3 p; in vec3 n; in vec2 uv; uniform vec2 rightDir;
        out vec2 tex; out float light;
        void main() {
            vec2 depthDir=vec2(-rightDir.y,rightDir.x);
            gl_Position=vec4(dot(p.xz,rightDir)/3.2,(p.y-.0)/4.75*2.-1.,dot(p.xz,depthDir)/7.,1.);
            tex=uv; light=.72+.28*max(0.,dot(normalize(n),normalize(vec3(.5,.8,.2))));
        }""", fragment_shader="""#version 330
        uniform sampler2D picture; in vec2 tex; in float light; out vec4 color;
        void main(){vec4 sampleColor=texture(picture,tex); if(sampleColor.a<.45) discard;
                    color=vec4(sampleColor.rgb*light,1.);}""")
    primitives = []
    for part in model["meshes"][0]["primitives"]:
        material = model["materials"][part["material"]]
        slot = material["pbrMetallicRoughness"]["baseColorTexture"]
        idx = model["textures"][slot["index"]]["source"]
        im = Image.open(file(model["images"][idx]["uri"])).convert("RGBA")
        if material.get("alphaMode") == "BLEND":
            alpha_url = asset["leaves_alpha"]["1k"]["png"]["url"]
            im.putalpha(Image.open(fetch(alpha_url, folder / "leaf_alpha.png")).convert("L"))
        tex = ctx.texture(im.size, 4, im.tobytes())
        tex.build_mipmaps()
        attr = part["attributes"]
        uv = accessor(attr["TEXCOORD_" + str(slot.get("texCoord", 0))])
        transform = slot.get("extensions", {}).get("KHR_texture_transform", {})
        uv = uv * transform.get("scale", (1, 1)) + transform.get("offset", (0, 0))
        verts = np.column_stack((accessor(attr["POSITION"]), accessor(attr["NORMAL"]), uv)).astype("f4")
        idx = accessor(part["indices"]).astype("u4")
        vao = ctx.vertex_array(shader, [(ctx.buffer(verts.tobytes()), "3f 3f 2f", "p", "n", "uv")],
                               index_buffer=ctx.buffer(idx.tobytes()))
        primitives.append((tex, vao))
    size = 1200
    frame = ctx.simple_framebuffer((size, size), components=4)
    frame.use()
    ctx.enable(moderngl.DEPTH_TEST)
    cards = Image.new("RGBA", (2048, 1024))
    for i, direction in enumerate(((1, 0), (0, 1))):
        shader["rightDir"].value = direction
        frame.clear(0, 0, 0, 0)
        for tex, vao in primitives:
            tex.use()
            vao.render()
        im = Image.frombytes("RGBA", (size, size), frame.read(components=4)).transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        im = im.resize((1024, 1024), Image.Resampling.LANCZOS)
        rgba = np.array(im)
        hole = rgba[:, :, 3] < 8
        ids = ndimage.distance_transform_edt(hole, return_distances=False, return_indices=True)
        rgba[hole, :3] = rgba[ids[0][hole], ids[1][hole], :3]
        cards.paste(Image.fromarray(rgba), (i * 1024, 0))
    cards.save(output)
    ctx.release()


def tree_cards(x, y, z, height, geom, crown=None):
    angle = (x * 1.9 + y * .7) % math.pi
    width = crown / 2 if crown else height * 3.2 / 4.75
    for i in range(2):
        azimuth = angle + math.pi * i / 2
        dx, dy = math.cos(azimuth), math.sin(azimuth)
        coords = [(x+side*width*dx, y+side*width*dy, z-.05+level*height,
                   (i+(side+1)*.5)*.5, 1-level, dy, -dx, 0)
                  for side, level in ((-1, 0), (1, 0), (1, 1), (-1, 1))]
        geom.extend(coords[j] for j in (0,1,2,0,2,3))


def plant(path, ring, altitude, geom):
    trunks = []
    for _, obj in etree.iterparse(str(path), events=("end",), tag="{*}SolitaryVegetationObject", huge_tree=True):
        for lod in (3, 2, 1, 0):
            geometry = obj.find("{*}lod%dGeometry" % lod)
            if geometry is not None:
                loops = geometry.findall(".//{*}posList") or geometry.findall(".//{*}pos")
                if loops:
                    break
        else:
            loops = []
        if loops and max(abs(ring(loops[0].text)[0])) <= 300:
            pts = np.concatenate([np.fromstring(l.text, sep=" ").reshape(-1, 3) for l in loops])
            stem = pts[pts[:, 2] < pts[:, 2].min() + .4].mean(axis=0)
            x, y = ring(" ".join(map(str, stem)))[0]
            if max(abs(x), abs(y)) < 250:
                height = float(obj.findtext("{*}height") or np.ptp(pts[:, 2]) or 6)
                crown = float(obj.findtext("{*}crownDiameter") or 0)
                tree_cards(x, y, altitude(x, y), height, geom, crown)
                trunks.append((x, y))
        obj.clear()
        while obj.getprevious() is not None:
            del obj.getparent()[0]
    return trunks
