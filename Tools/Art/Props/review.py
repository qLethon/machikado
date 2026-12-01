"""Render the converted props from the game files, beside a runner-sized marker.

    blender --background --factory-startup --python Tools/Art/Props/review.py -- <out.png> [id ...]

Reads Content/District/Props/<id>/prop.mesh and Facades/Kannai_<n>.jpg exactly as
the district loader would (MWZ4 -> MW04, batches after district::materialCount),
so axes, UV orientation and toy scale are checked on the shipped data. Each tile
shows the prop with a 1.55 m blue post (the standing runner), a 1.07 m mark (the
apex of a plain jump) and a 0.34 m mark (the highest step walked up without
jumping).
"""
import json
import math
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[3]
PROPS = ROOT / "Content/District/Props"
MATERIAL_COUNT = 9
args = sys.argv[sys.argv.index("--") + 1:]
OUT = Path(args[0]).resolve()
MANIFEST = json.loads((PROPS / "props.json").read_text(encoding="utf-8"))
IDS = args[1:] or list(MANIFEST["props"])
TILES = OUT.with_suffix("")
TILES.mkdir(parents=True, exist_ok=True)


def read_mesh(path):
    data = path.read_bytes()
    assert data[:4] == b"MWZ4"
    raw = zlib.decompress(data[8:])
    assert raw[:4] == b"MW04"
    count, = struct.unpack_from("<I", raw, 4)
    pos, batches = 8, []
    for _ in range(count):
        n, = struct.unpack_from("<I", raw, pos)
        pos += 4
        batches.append(struct.unpack_from(f"<{n * 8}f", raw, pos))
        pos += n * 32
    return batches[MATERIAL_COUNT:]


def flat(name, colour):
    m = bpy.data.materials.new(name)
    m.diffuse_color = colour
    m.use_nodes = True
    m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = colour
    return m


def render(asset_id):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x, scene.render.resolution_y = 480, 400
    scene.view_settings.view_transform = "AgX"
    world = bpy.data.worlds.new("World")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (.82, .84, .88, 1)
    scene.world = world
    lo, hi = Vector((1e9,) * 3), Vector((-1e9,) * 3)
    for n, values in enumerate(read_mesh(PROPS / asset_id / "prop.mesh")):
        tris = len(values) // 24
        verts = [(values[i * 8], values[i * 8 + 1], values[i * 8 + 2]) for i in range(tris * 3)]
        mesh = bpy.data.meshes.new(f"{asset_id}_{n}")
        mesh.from_pydata(verts, [], [(3 * t, 3 * t + 1, 3 * t + 2) for t in range(tris)])
        layer = mesh.uv_layers.new()
        for loop in mesh.loops:  # Game UVs have v down the image; Blender has v up.
            i = loop.vertex_index * 8
            layer.data[loop.index].uv = (values[i + 3], 1 - values[i + 4])
        mesh.shade_smooth()
        material = bpy.data.materials.new(f"sheet{n}")
        material.use_nodes = True
        tex = material.node_tree.nodes.new("ShaderNodeTexImage")
        tex.image = bpy.data.images.load(str(PROPS / asset_id / "Facades" / f"Kannai_{n}.jpg"))
        material.node_tree.links.new(tex.outputs["Color"],
                                     material.node_tree.nodes["Principled BSDF"].inputs["Base Color"])
        mesh.materials.append(material)
        obj = bpy.data.objects.new(mesh.name, mesh)
        scene.collection.objects.link(obj)
        for v in verts:
            lo = Vector(map(min, lo, v))
            hi = Vector(map(max, hi, v))
    # Reference posts in front-left of the footprint.
    x, y = lo.x - .8, lo.y - .2
    for height, colour in ((1.55, (.15, .35, .9, 1)), (1.07, (1, .75, .1, 1)), (.34, (.9, .2, .2, 1))):
        bpy.ops.mesh.primitive_cylinder_add(radius=.18, depth=height, location=(x, y, height / 2))
        bpy.context.object.data.materials.append(flat(f"post{height}", colour))
        x -= .45
    lo.x = x
    size = hi - lo
    centre = (lo + hi) / 2
    radius = max(size.length / 2, .5)
    bpy.ops.mesh.primitive_plane_add(size=radius * 30, location=(centre.x, centre.y, 0))
    bpy.context.object.data.materials.append(flat("floor", (.55, .56, .58, 1)))
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 3.5
    sun.rotation_euler = (math.radians(50), 0, math.radians(30))
    scene.collection.objects.link(sun)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    direction = Vector((.75, -1.2, .7)).normalized()
    camera.location = centre + direction * radius / math.sin(math.radians(19))
    camera.rotation_euler = (-direction).to_track_quat("-Z", "Y").to_euler()
    scene.render.filepath = str(TILES / f"{asset_id}.png")
    bpy.ops.render.render(write_still=True)


for asset_id in IDS:
    render(asset_id)
TILE_SCRIPT = r"""
import json, sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
tiles, out, manifest = Path(sys.argv[1]), Path(sys.argv[2]), json.loads(Path(sys.argv[3]).read_text(encoding="utf-8"))
ids = sys.argv[4:]
font = ImageFont.truetype("C:/Windows/Fonts/meiryo.ttc", 18)
cols, w, h = 6, 480, 400 + 50
sheet = Image.new("RGB", (cols * w, -(-len(ids) // cols) * h), "#20242a")
draw = ImageDraw.Draw(sheet)
for i, asset_id in enumerate(ids):
    x, y = i % cols * w, i // cols * h
    sheet.paste(Image.open(tiles / f"{asset_id}.png").convert("RGB"), (x, y))
    p = manifest["props"][asset_id]
    draw.text((x + 8, y + 404), p["name"] + {"terrain": "（地形）", "cover": "（遮蔽）", "building": "（建物）"}[p["role"]], fill="#f2f2f2", font=font)
    draw.text((x + 8, y + 426), "{:.1f} x {:.1f} x 高さ{:.1f} m".format(*p["size_m"]), fill="#a8b3bf", font=font)
sheet.save(out)
"""
subprocess.run(["py", "-3", "-c", TILE_SCRIPT, str(TILES), str(OUT), str(PROPS / "props.json"), *IDS], check=True)
print(f"Review sheet: {OUT}")
