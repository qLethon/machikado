"""Render one review thumbnail per downloaded preset, then tile them with labels.

Run with Blender (it re-invokes itself for the tiling step through Pillow):
    blender --background --factory-startup --python Tools/Art/Props/contact_sheet.py -- <out.png>

Each asset is imported alone, framed from the same three-quarter angle on a
neutral floor under the same light, so colour and shape compare fairly. The
label shows the Poly Haven ID and the real-world size from its bounding box.
"""
import json
import math
import subprocess
import sys
from pathlib import Path

import bpy
from mathutils import Vector

HERE = Path(__file__).resolve().parent
VENDOR = HERE / "Vendor"
LEDGER = json.loads((HERE / "sources.json").read_text(encoding="utf-8"))
OUT = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
TILES = OUT.with_suffix("")
TILES.mkdir(parents=True, exist_ok=True)


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = scene.render.resolution_y = 384
    scene.render.film_transparent = False
    scene.view_settings.view_transform = "AgX"
    world = bpy.data.worlds.new("World")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (0.82, 0.84, 0.88, 1)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.9
    scene.world = world
    return scene


def render(asset_id, record):
    scene = reset()
    gltf = next((VENDOR / asset_id).glob("*.gltf"))
    bpy.ops.import_scene.gltf(filepath=str(gltf))
    meshes = [o for o in scene.objects if o.type == "MESH"]
    corners = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    lo = Vector(min(c[i] for c in corners) for i in range(3))
    hi = Vector(max(c[i] for c in corners) for i in range(3))
    size = hi - lo
    centre = (lo + hi) / 2
    radius = max(size.length / 2, 0.05)
    bpy.ops.mesh.primitive_plane_add(size=radius * 20, location=(centre.x, centre.y, lo.z))
    floor = bpy.context.object
    material = bpy.data.materials.new("Floor")
    material.diffuse_color = (0.55, 0.56, 0.58, 1)
    floor.data.materials.append(material)
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 3.5
    sun.rotation_euler = (math.radians(50), 0, math.radians(30))
    scene.collection.objects.link(sun)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    camera.data.lens = 50
    scene.collection.objects.link(camera)
    scene.camera = camera
    direction = Vector((1, -1.2, 0.8)).normalized()
    distance = radius / math.sin(math.radians(17)) * 1.05
    camera.location = centre + direction * distance
    camera.rotation_euler = (-direction).to_track_quat("-Z", "Y").to_euler()
    scene.render.filepath = str(TILES / f"{asset_id}.png")
    bpy.ops.render.render(write_still=True)
    return [round(v, 2) for v in size]


sizes = {}
for asset_id, record in sorted(LEDGER.items(), key=lambda kv: (kv[1]["role"] != "terrain", kv[0])):
    sizes[asset_id] = render(asset_id, record)
(TILES / "sizes.json").write_text(json.dumps(sizes, indent=2), encoding="utf-8")

TILE_SCRIPT = r"""
import json, sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
tiles, out, ledger = Path(sys.argv[1]), Path(sys.argv[2]), json.loads(Path(sys.argv[3]).read_text(encoding="utf-8"))
sizes = json.loads((tiles / "sizes.json").read_text(encoding="utf-8"))
font = ImageFont.truetype("C:/Windows/Fonts/meiryo.ttc", 17)
cols, w, h = 6, 384, 384 + 48
sheet = Image.new("RGB", (cols * w, -(-len(sizes) // cols) * h), "#20242a")
draw = ImageDraw.Draw(sheet)
for i, (asset_id, size) in enumerate(sizes.items()):
    x, y = i % cols * w, i // cols * h
    sheet.paste(Image.open(tiles / f"{asset_id}.png").convert("RGB"), (x, y))
    tag = "地形" if ledger[asset_id]["role"] == "terrain" else "遮蔽"
    draw.text((x + 8, y + 388), f"[{tag}] {asset_id}", fill="#f2f2f2", font=font)
    draw.text((x + 8, y + 410), "{:.2f} x {:.2f} x {:.2f} m".format(*size), fill="#a8b3bf", font=font)
sheet.save(out)
"""
subprocess.run(["py", "-3", "-c", TILE_SCRIPT, str(TILES), str(OUT), str(HERE / "sources.json")], check=True)
print(f"Contact sheet: {OUT}")
