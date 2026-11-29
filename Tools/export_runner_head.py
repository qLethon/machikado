"""Run inside Blender. Read the rest-pose head, with evaluated modifiers and per-corner UVs."""
from contextlib import ExitStack
from pathlib import Path
import sys

import bpy
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from export_playable_character import portrait_channels


def export(destination):
    collection = bpy.data.collections["Runner Head"]
    paint = bpy.data.images["Runner head albedo"]
    for armature in bpy.data.armatures:
        armature.pose_position = "REST"
    # The authoring scene can have a separate display scale from the procedural body.
    gameplay_space = bpy.context.scene.get("runner_gameplay_space")
    world_to_gameplay = gameplay_space.matrix_world.inverted() if gameplay_space is not None else None
    rig = bpy.data.objects["Runner rig"]
    rebased = rig.matrix_world if world_to_gameplay is None else world_to_gameplay @ rig.matrix_world
    bone_names = ["Head", "Chest"]
    hair_parents, hair_pivots = [], []
    for joint in rig.data.bones:
        if joint.get("runner_export_parent") != "Head":
            continue
        parent = next((p.name for p in joint.parent_recursive if p.name in bone_names), None)
        if parent is None:
            raise ValueError(f"{joint.name} needs an exported parent")
        x, y, z = rebased @ joint.head_local
        hair_parents.append(parent)
        hair_pivots.append((x, z, -y))
        bone_names.append(joint.name)
    positions, uvs, joints, weights, triangles = [], [], [], [], []
    lighting = []
    has_portrait = any(obj.get("mapwar_light_role") for obj in collection.all_objects)
    part_names, part_ranges = [], []
    for source in list(collection.all_objects):
        if source.type != "MESH" or source.hide_render:
            continue
        with ExitStack() as cleanup:
            # NPCs skin every vertex on the CPU. Keep the dense editable surfaces in Blender.
            ratio = source.get("gameplay_mesh_ratio", .38)
            if len(source.data.vertices) > 400 and ratio < 1:
                simplify = source.modifiers.new("Gameplay mesh", "DECIMATE")
                cleanup.callback(source.modifiers.remove, simplify)
                simplify.ratio = ratio
            graph = bpy.context.evaluated_depsgraph_get()
            obj = source.evaluated_get(graph)
            to_gameplay = obj.matrix_world if world_to_gameplay is None else world_to_gameplay @ obj.matrix_world
            mesh = obj.to_mesh()
            try:
                mesh.calc_loop_triangles()
                lookup = {}
                texcoords = mesh.uv_layers.active.data
                samples = portrait_channels(source, mesh) if has_portrait else None
                first_triangle = len(triangles)
                for tri in mesh.loop_triangles:
                    indices = []
                    for loop in tri.loops:
                        vertex = mesh.vertices[mesh.loops[loop].vertex_index]
                        u, v = texcoords[loop].uv
                        key = (vertex.index, u, v)
                        if key not in lookup:
                            influences = sorted(
                                ((bone_names.index(obj.vertex_groups[g.group].name), g.weight)
                                 for g in vertex.groups if g.weight > .0001),
                                key=lambda item: -item[1])[:4]
                            total = sum(w for _, w in influences)
                            if total <= 0:
                                raise ValueError(f"Unweighted vertex in {source.name}")
                            x, y, z = to_gameplay @ vertex.co
                            lookup[key] = len(positions)
                            positions.append((x, z, -y))
                            if samples is not None:
                                lighting.append(samples[vertex.index])
                            uvs.append((u, 1 - v))
                            joints.append(([i for i, _ in influences] + [0] * 4)[:4])
                            weights.append(([w/total for _, w in influences] + [0.] * 4)[:4])
                        indices.append(lookup[key])
                    triangles.append(indices)
                if source.name.startswith(("Base | facial topology", "Base | curved eye whites",
                                           "Base | painted iris ", "Base | traced upper lash ")):
                    part_names.append(source.name)
                    part_ranges.append((first_triangle, len(triangles) - first_triangle))
            finally:
                obj.to_mesh_clear()
    if not triangles:
        raise ValueError("Runner Head has no visible geometry")
    np.savez(destination / "mesh.npz", position=positions, uv=uvs, joints=joints, weights=weights,
             bone_names=bone_names, hair_parents=hair_parents, hair_pivots=hair_pivots, triangles=triangles,
             part_names=part_names, part_ranges=part_ranges, lighting=lighting)
    # Saving the image picks up paint edits stored in the .blend as well as packed originals.
    paint.save(filepath=str(destination / "paint.png"))
    iris = bpy.data.images.get("Runner | turquoise iris")
    if iris is not None:
        iris.save(filepath=str(destination / "iris.png"))


if __name__ == "__main__":
    export(Path(sys.argv[sys.argv.index("--") + 1]))

