"""Render a stage from its district files: a 3/4 overview and a player's eye view.

    blender --background --factory-startup --python Tools/Art/Stages/review.py -- <stage id> <out.png>

Reads Content/District/Stages/<id>/district.mesh and Facades/Kannai_<n>.jpg as
the game does (batches after district::materialCount; batch 0 is the undrawn
contact layer), so the review shows the shipped data. The overview uses the
concept image's high three-quarter angle with the near walls and ceiling
hidden; the eye view stands a 1.55 m runner on the build surface near its
south-west corner. Also writes the stage's selector.png (the map selector layout).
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
args = sys.argv[sys.argv.index("--") + 1:]
STAGE = ROOT / "Content/District/Stages" / args[0]
OUT = Path(args[1]).resolve()
SELECTOR_ONLY = "--selector-only" in args[2:]
MANIFEST = json.loads((STAGE / "district.json").read_text(encoding="utf-8"))
MATERIAL_COUNT = 9

data = (STAGE / "district.mesh").read_bytes()
raw = zlib.decompress(data[8:]) if data[:4] == b"MWZ4" else data
count, = struct.unpack_from("<I", raw, 4)
pos, batches = 8, []
for _ in range(count):
    n, = struct.unpack_from("<I", raw, pos)
    pos += 4
    batches.append(struct.unpack_from(f"<{n * 8}f", raw, pos))
    pos += n * 32

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = "BLENDER_EEVEE"
scene.view_settings.view_transform = "AgX"
world = bpy.data.worlds.new("World")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (.75, .8, .9, 1)
world.node_tree.nodes["Background"].inputs[1].default_value = .6
scene.world = world
objects = []
for n, values in enumerate(batches[MATERIAL_COUNT:]):
    tris = len(values) // 24
    if not tris:
        continue
    verts = [(values[i * 8], values[i * 8 + 1], values[i * 8 + 2]) for i in range(tris * 3)]
    normals = [(values[i * 24 + 5], values[i * 24 + 6], values[i * 24 + 7]) for i in range(tris)]
    mesh = bpy.data.meshes.new(f"sheet{n}")
    mesh.from_pydata(verts, [], [(3 * t, 3 * t + 1, 3 * t + 2) for t in range(tris)])
    layer = mesh.uv_layers.new()
    for loop in mesh.loops:
        i = loop.vertex_index * 8
        layer.data[loop.index].uv = (values[i + 3], 1 - values[i + 4])
    material = bpy.data.materials.new(f"sheet{n}")
    material.use_nodes = True
    material.use_backface_culling = True
    nodes = material.node_tree.nodes
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(STAGE / "Facades" / f"Kannai_{n}.jpg"))
    bsdf = nodes["Principled BSDF"]
    material.node_tree.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    bsdf.inputs["Roughness"].default_value = .7
    mesh.materials.append(material)
    obj = bpy.data.objects.new(mesh.name, mesh)
    scene.collection.objects.link(obj)
    objects.append((obj, normals, verts))

sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
sun.data.energy = 3.0
sun.data.angle = math.radians(8)
sun.rotation_euler = (math.radians(50), 0, math.radians(200))
scene.collection.objects.link(sun)
for x in (-30, 30):
    lamp = bpy.data.objects.new("Fill", bpy.data.lights.new("Fill", "AREA"))
    lamp.data.energy = 45000
    lamp.data.size = 30
    lamp.location = (x, 0, 22)
    scene.collection.objects.link(lamp)

camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
scene.collection.objects.link(camera)
scene.camera = camera
surface = MANIFEST["stage"]["build_surface"]


def shot(path, location, target, lens, size):
    camera.location = Vector(location)
    camera.rotation_euler = (Vector(target) - camera.location).to_track_quat("-Z", "Y").to_euler()
    camera.data.lens = lens
    scene.render.resolution_x, scene.render.resolution_y = size
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)


overview = OUT.with_name(OUT.stem + "-overview.png")
eye = OUT.with_name(OUT.stem + "-eye.png")
# Like the concept: from outside the south-east corner, high up. Back-face
# culling hides the near walls and ceiling, which face into the room.
# Frame everything but the outdoor picture behind the window.
view_sheets = {int(v["sheet"].split("_")[-1].split(".")[0]) for k, v in MANIFEST["stage"]["materials"].items()
               if k.startswith("view")}
pts = [v for n, (_, _, verts) in enumerate(objects) if n not in view_sheets for v in verts]
lo = Vector(tuple(min(p[i] for p in pts) for i in range(3)))
hi = Vector(tuple(max(p[i] for p in pts) for i in range(3)))
size = max(hi.x - lo.x, hi.y - lo.y)
centre = (lo + hi) / 2
shot(overview, (centre.x + .62 * size, centre.y - .8 * size, hi.z + .55 * size), (centre.x, centre.y + .03 * size, lo.z + .15 * (hi.z - lo.z)),
     30, (700, 438) if SELECTOR_ONLY else (1600, 1000))
if not SELECTOR_ONLY:
    # Stand on the first walkable surface (the build surface, or a floating board when that is water).
    first = MANIFEST["stage"]["walkable"][0]
    xs, ys = [q[0] for q in first["polygon"]], [q[1] for q in first["polygon"]]
    x0, y0, x1, y1, z = min(xs), min(ys), max(xs), max(ys), first["z"]
    x0, y0 = x0 + (x1 - x0) * .2 - 4, y0 + (y1 - y0) * .2 - 4  # Inside the polygon, south-west of its middle.
    shot(eye, (x0 + 4, y0 + 4, z + 1.40), ((x0 + x1) / 2 + (x1 - x0) * .3, (y0 + y1) / 2 + (y1 - y0) * .3, z + 4.0), 22, (1600, 900))
    if any(k.startswith("view") for k in MANIFEST["stage"]["materials"]):
        # From the table top, looking out of the north window.
        walls = [v for n, (_, _, verts) in enumerate(objects) if n not in view_sheets for v in verts]
        north = max(v[1] for v in walls)
        shot(OUT.with_name(OUT.stem + "-window.png"), (0, (y0 + y1) / 2, z + 1.4), (0, north, z + .35 * (north - (y0 + y1) / 2)), 28, (1600, 900))
TILE = r"""
import sys
from PIL import Image
overview, eye, out, chart = sys.argv[1:5]
a = Image.open(overview).convert("RGB")
if eye:
    b = Image.open(eye).convert("RGB")
    b = b.resize((a.width, a.width * b.height // b.width))
    sheet = Image.new("RGB", (a.width, a.height + b.height), "black")
    sheet.paste(a, (0, 0)); sheet.paste(b, (0, a.height)); sheet.save(out)
selector = Image.new("RGB", (1280, 720), "#1d272d")
selector.paste(a.resize((350, 219), Image.Resampling.LANCZOS), (74, 88))
selector.paste(Image.open(chart).convert("RGB").resize((584, 584), Image.Resampling.LANCZOS), (574, 72))
selector.save(sys.argv[5])
"""
subprocess.run(["uv", "run", "--with", "pillow", "python", "-c", TILE, str(overview),
                "" if SELECTOR_ONLY else str(eye), str(OUT), str(STAGE / "chart.png"),
                str(STAGE / "selector.png")], check=True)
print(f"Stage review: {OUT}")
