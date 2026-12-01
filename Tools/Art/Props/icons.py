"""Render the map builder's palette icons from the shipped prop meshes.

    blender --background --factory-startup --python Tools/Art/Props/icons.py [-- id ...]

Writes Content/District/Props/<id>/icon.png: 256 px, transparent background,
the prop alone from the same raised three-quarter angle under the same light,
framed to its own size (the palette shows the size class as a separate badge).
Reads prop.mesh and Facades/Kannai_<n>.jpg exactly as the game does.
"""
import json
import math
import struct
import sys
import zlib
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[3]
PROPS = ROOT / "Content/District/Props"
MATERIAL_COUNT = 9
args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
IDS = args or list(json.loads((PROPS / "props.json").read_text(encoding="utf-8"))["props"])


def read_mesh(path):
    data = path.read_bytes()
    raw = zlib.decompress(data[8:])
    count, = struct.unpack_from("<I", raw, 4)
    pos, batches = 8, []
    for _ in range(count):
        n, = struct.unpack_from("<I", raw, pos)
        pos += 4
        batches.append(struct.unpack_from(f"<{n * 8}f", raw, pos))
        pos += n * 32
    return batches[MATERIAL_COUNT:]


def render(asset_id):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = scene.render.resolution_y = 256
    scene.render.film_transparent = True
    scene.view_settings.view_transform = "Standard"
    world = bpy.data.worlds.new("World")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (.9, .92, .95, 1)
    world.node_tree.nodes["Background"].inputs[1].default_value = .9
    scene.world = world
    lo, hi = Vector((1e9,) * 3), Vector((-1e9,) * 3)
    for n, values in enumerate(read_mesh(PROPS / asset_id / "prop.mesh")):
        tris = len(values) // 24
        if not tris:
            continue
        verts = [(values[i * 8], values[i * 8 + 1], values[i * 8 + 2]) for i in range(tris * 3)]
        mesh = bpy.data.meshes.new(f"{asset_id}_{n}")
        mesh.from_pydata(verts, [], [(3 * t, 3 * t + 1, 3 * t + 2) for t in range(tris)])
        layer = mesh.uv_layers.new()
        for loop in mesh.loops:
            i = loop.vertex_index * 8
            layer.data[loop.index].uv = (values[i + 3], 1 - values[i + 4])
        mesh.shade_smooth()
        material = bpy.data.materials.new(f"sheet{n}")
        material.use_nodes = True
        tex = material.node_tree.nodes.new("ShaderNodeTexImage")
        tex.image = bpy.data.images.load(str(PROPS / asset_id / "Facades" / f"Kannai_{n}.jpg"))
        material.node_tree.links.new(tex.outputs["Color"], material.node_tree.nodes["Principled BSDF"].inputs["Base Color"])
        mesh.materials.append(material)
        scene.collection.objects.link(bpy.data.objects.new(mesh.name, mesh))
        for v in verts:
            lo = Vector(map(min, lo, v))
            hi = Vector(map(max, hi, v))
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 3.2
    sun.rotation_euler = (math.radians(45), 0, math.radians(35))
    scene.collection.objects.link(sun)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    camera.data.type = "ORTHO"
    scene.collection.objects.link(camera)
    scene.camera = camera
    centre = (lo + hi) / 2
    direction = Vector((.8, -1.1, .75)).normalized()
    radius = max((hi - lo).length / 2, .1)
    camera.location = centre + direction * radius * 4
    camera.rotation_euler = (-direction).to_track_quat("-Z", "Y").to_euler()
    camera.data.ortho_scale = radius * 2.05
    camera.data.clip_end = radius * 10
    scene.render.filepath = str(PROPS / asset_id / "icon.png")
    bpy.ops.render.render(write_still=True)


for asset_id in IDS:
    render(asset_id)
print(f"Rendered {len(IDS)} icons")
