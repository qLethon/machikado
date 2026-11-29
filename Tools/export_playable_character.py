"""Export a studio .blend to Mapwar's single-skin, single-atlas GLB.

Run Blender in background with --python this_file -- output.glb working_folder.
The eight orthographic plates capture the studio's painted and procedural shaders.
For a moving overlay, give its meshes a shared mapwar_atlas_layer string and set
mapwar_revealed_by_motion on the surfaces exposed by the motion. The export
packs only the newly exposed parts of each layer's plates at their original scale.
Set mapwar_isolate_atlas on a garment to project its whole layer without adjacent limbs.
"""
import json
import math
import os
import struct
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

WIDTH, HEIGHT = 768, 1536
SCALE = 1.65
CENTER = Vector((0, 0, .775))


def portrait_views(scene, folder):
    camera = scene.camera
    camera.parent = None
    camera.constraints.clear()
    camera.scale = (1,1,1)
    camera.data.type = 'ORTHO'
    camera.data.ortho_scale = SCALE
    scene.render.resolution_x, scene.render.resolution_y = WIDTH, HEIGHT
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA'
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    prefs = bpy.context.preferences.addons['cycles'].preferences
    scene.cycles.device = 'CPU'
    for backend in (() if os.getenv('MAPWAR_BAKE_DEVICE')=='CPU' else ('OPTIX', 'CUDA', 'HIP', 'METAL')):
        try:
            prefs.compute_device_type = backend
            prefs.refresh_devices()
            devices = [d for d in prefs.devices if d.type == backend]
            if devices:
                for device in prefs.devices:
                    device.use = device.type == backend
                scene.cycles.device = 'GPU'
                break
        except TypeError:
            continue
    views = []
    for i in range(8):
        angle = i * math.pi / 4
        outward = Vector((math.sin(angle), -math.cos(angle), .045)).normalized()
        rotation = (-outward).to_track_quat('-Z', 'Y')
        camera.location = CENTER + 4 * outward
        camera.rotation_euler = rotation.to_euler()
        views.append((outward, rotation @ Vector((1, 0, 0)), rotation @ Vector((0, 1, 0))))
        scene.render.filepath = str(folder / f'view-{i}.png')
        bpy.ops.render.render(write_still=True)
    return views


def skeleton(rig):
    source = {'hips': ('Pelvis', None), 'spine': ('Chest', 'Pelvis'), 'head': ('Head', 'Chest')}
    for side, suffix in [('right', 'R'), ('left', 'L')]:
        for name, target, parent in [('UpperLeg','Thigh','Pelvis'), ('LowerLeg','Shin','Thigh'),
                                     ('Foot','Foot','Shin'), ('UpperArm','Arm','Chest'),
                                     ('LowerArm','Forearm','Arm'), ('Hand','Hand','Forearm')]:
            source[side+name] = (target+suffix, parent if parent in ('Pelvis','Chest') else parent+suffix)
    bones = [(name, parent, rig.matrix_world @ rig.data.bones[key].head_local)
             for key,(name,parent) in source.items()]
    hand = rig.matrix_world @ rig.data.bones['rightHand'].tail_local
    bones.append(('Pulse', 'HandR', hand + Vector((0,-.07,0))))
    # The runtime composes rotations about world-aligned rest pivots. Keep
    # authored hair chains and collapse unused control bones to their nearest
    # exported parent.
    indices = {name: i for i, name in enumerate(source)}
    for joint in rig.data.bones:
        if not joint.name.startswith('Hair.'):
            continue
        parent = next((p for p in joint.parent_recursive if p.name in indices), None)
        if parent is None:
            raise ValueError(f'Hair joint {joint.name} has no exported parent')
        indices[joint.name] = len(bones)
        bones.append((joint.name, bones[indices[parent.name]][0],
                      rig.matrix_world @ joint.head_local))
    for side, suffix in [('right','R'),('left','L')]:
        for digit in ('Thumb','Index','Middle','Ring','Little'):
            parent = 'Hand'+suffix
            for n, segment in enumerate(('Proximal','Intermediate','Distal'), 1):
                joint = rig.data.bones[side+digit+segment]
                name = f'{digit}{n}{suffix}'
                indices[joint.name] = len(bones)
                bones.append((name,parent,rig.matrix_world @ joint.head_local))
                parent = name
            bones.append((digit+'Tip'+suffix,parent,rig.matrix_world @ joint.tail_local))
    lookup = {}
    for joint in rig.data.bones:
        ancestor = joint
        while ancestor and ancestor.name not in indices:
            ancestor = ancestor.parent
        if ancestor:
            lookup[joint.name] = indices[ancestor.name]
    return bones, lookup


def portrait_channels(obj, mesh):
    """Per-vertex inputs shared with the Unreal portrait material."""
    role = {'skin': .33, 'face': .67, 'hair': 1.}.get(obj.get('mapwar_light_role'), 0.)
    contact = mesh.attributes.get('mapwar_light_occlusion')
    cheek = mesh.attributes.get('mapwar_cheek_coordinate')
    return [(role, contact.data[i].value if contact else 0., cheek.data[i].value if cheek else .5)
            for i in range(len(mesh.vertices))]


def extract(scene, lookup, face_roles=None, lighting=None, skirt_depth=None, garment_charts=None):
    objects = [o for o in scene.objects if o.type=='MESH' and not o.hide_render and o.visible_get()]
    for obj in objects:
        # Dense hair rigs need the authored edge loops between their neighbouring joints.
        if len(obj.data.vertices)>400 and obj.name!='Body' and not obj.get('mapwar_preserve_tessellation', False):
            lod = obj.modifiers.new('Gameplay tessellation', 'DECIMATE')
            lod.ratio = .19 if len(obj.data.vertices)>1500 else .45
            lod.show_render = False
    graph = bpy.context.evaluated_depsgraph_get()
    points, normals, weights, joints, faces = [], [], [], [], []
    for obj in objects:
        solved = obj.evaluated_get(graph)
        mesh = solved.to_mesh()
        mesh.calc_loop_triangles()
        start = len(points)
        world = solved.matrix_world
        normal = world.to_3x3().inverted_safe().transposed()
        groups = {g.index:lookup[g.name] for g in obj.vertex_groups if g.name in lookup}
        # Sleeves and buttons were proximity-weighted on the dress form. Cuffs
        # follow the wrist and should never fold around an individual thumb.
        if obj.name!='Body':
            for group in obj.vertex_groups:
                for side in ('left','right'):
                    if group.name.startswith(tuple(side+d for d in ('Thumb','Index','Middle','Ring','Little'))):
                        groups[group.index]=lookup[side+'Hand']
        if lighting is not None:
            lighting.extend(portrait_channels(obj, mesh))
        span = obj.get('mapwar_skirt_span')
        for vert in mesh.vertices:
            points.append(tuple(world @ vert.co))
            if skirt_depth is not None:
                skirt_depth.append(max(0., min(1., (span[0]-points[-1][2])/(span[0]-span[1]))) if span else -1.)
            normals.append(tuple((normal @ vert.normal).normalized()))
            mapped = {}
            for group in vert.groups:
                if group.group in groups and group.weight>0:
                    j = groups[group.group]
                    mapped[j] = mapped.get(j,0.) + group.weight
            influences = sorted(mapped.items(),key=lambda item:-item[1])[:4]
            if not influences:
                influences = [(lookup.get(obj.parent_bone,lookup['head']),1.)]
            total = sum(w for j,w in influences)
            joints.append(([j for j,w in influences]+[0]*4)[:4])
            weights.append(([w/total for j,w in influences]+[0.]*4)[:4])
        if garment_charts is not None:
            for slot,material in enumerate(mesh.materials):
                image_name = material.get('mapwar_direct_atlas') if material else None
                if not image_name:
                    continue
                coords = mesh.uv_layers['Garment chart'].data
                entry = garment_charts.setdefault(image_name,(tuple(bpy.data.images[image_name].size),[],[]))
                for tri in mesh.loop_triangles:
                    if tri.material_index == slot:
                        entry[1].append(len(faces)+tri.index)
                        entry[2].append([(coords[i].uv.x,1-coords[i].uv.y) for i in tri.loops])
        faces.extend(tuple(start+i for i in t.vertices) for t in mesh.loop_triangles)
        if face_roles is not None:
            coverage = 'isolated' if obj.get('mapwar_isolate_atlas') else bool(obj.get('mapwar_revealed_by_motion'))
            role = obj.get('mapwar_atlas_layer', 'base'), coverage
            face_roles.extend([role] * len(mesh.loop_triangles))
        solved.to_mesh_clear()
    return tuple(np.asarray(a) for a in (points,normals,weights,joints,faces))


def project_mesh(points, normals, faces, views):
    triangles = points[faces]
    centers = triangles.mean(axis=1)
    directions = np.asarray([tuple(v[0]) for v in views])
    surface = normals[faces].mean(axis=1)
    order = np.argsort(-(surface @ directions.T),axis=1)
    tree = BVHTree.FromPolygons(points, faces, all_triangles=True)
    selected = order[:,0].copy()
    for i, choices in enumerate(order):
        center = Vector(centers[i])
        for candidate in choices:
            ray = views[candidate][0]
            hit,_,_,_ = tree.ray_cast(center + ray * .0012,ray,2.)
            if hit is None:
                selected[i] = candidate
                break
    pairs = np.stack((faces, np.broadcast_to(selected[:,None],faces.shape)),axis=-1)
    keys,indices = np.unique(pairs.reshape(-1,2),axis=0,return_inverse=True)
    verts,tiles = keys.T
    relative = points[verts]-np.asarray(CENTER)
    right = np.asarray([tuple(v[1]) for v in views])[tiles]
    up = np.asarray([tuple(v[2]) for v in views])[tiles]
    u = .5+(relative*right).sum(axis=1)/(SCALE*WIDTH/HEIGHT)
    v = .5-(relative*up).sum(axis=1)/SCALE
    uv = np.column_stack(((tiles%4+np.clip(u,0,1))/4,(tiles//4+np.clip(v,0,1))/2))
    return verts, uv, indices.ravel()


def reveal_surfaces(points, uv, faces, views, face_roles):
    """Give surfaces occluded by another moving layer their own projection."""
    faces = faces.reshape(-1, 3)
    layers = np.asarray([role[0] for role in face_roles])
    candidates = [i for i, (_, revealed) in enumerate(face_roles) if revealed]
    tree = BVHTree.FromPolygons(points, faces, all_triangles=True)
    # Every triangle was assigned to one of the eight full-character plates.
    tile_xy = np.floor(uv[faces].mean(axis=1) * (4, 2)).astype(int)
    tiles = tile_xy[:, 0].clip(0, 3) + 4 * tile_xy[:, 1].clip(0, 1)
    corrections = np.zeros(len(faces), dtype=int)
    projections = {}
    pixel_coords = uv * (4 * WIDTH, 2 * HEIGHT)
    for i in candidates:
        key = str(layers[i]), int(tiles[i])
        if face_roles[i][1] == 'isolated':
            corrections[i] = projections.setdefault(key, len(projections) + 1)
            continue
        ray = views[tiles[i]][0]
        triangle = points[faces[i]]
        start = 2 * ray
        def covered(point):
            _, _, hit, _ = tree.ray_cast(point + start, -ray, 2.003)
            return hit is not None and layers[hit] != layers[i]
        corners = [Vector(p) for p in triangle]
        center = sum(corners, Vector()) / 3
        hidden = covered(center) or any(covered(p.lerp(center, .05)) for p in corners)
        if not hidden:
            # A fine lock crossing a broad skirt polygon can miss all four probes.
            # Sweep the projected triangle at texture resolution, including thin hem triangles.
            pixels = pixel_coords[faces[i]]
            edges = np.roll(pixels, -1, axis=0) - pixels
            longest = int(np.argmax(np.einsum('ij,ij->i', edges, edges)))
            length = float(np.linalg.norm(edges[longest]))
            left, right, peak = (corners[(longest+j)%3] for j in range(3))
            pole = pixels[(longest+2)%3] - pixels[longest]
            altitude = abs(edges[longest,0]*pole[1]-edges[longest,1]*pole[0]) / max(length, 1e-8)
            rows = max(1, math.ceil(altitude/2))
            for row in range(rows):
                level = (row+.5)/rows
                a, b = left.lerp(peak, level), right.lerp(peak, level)
                columns = max(1, math.ceil(length*(1-level)/2))
                if any(covered(a.lerp(b, (column+.5)/columns)) for column in range(columns)):
                    hidden = True
                    break
        if hidden:
            corrections[i] = projections.setdefault(key, len(projections) + 1)

    entries = np.stack((faces, np.broadcast_to(corrections[:, None], faces.shape)), axis=-1)
    unique, indices = np.unique(entries.reshape(-1, 2), axis=0, return_inverse=True)
    verts, projection = unique.T
    pixels = uv[verts] * (4 * WIDTH, 2 * HEIGHT)
    crops = []
    for (layer, tile), ident in projections.items():
        mask = projection == ident
        origin = np.array([(tile % 4) * WIDTH, (tile // 4) * HEIGHT])
        coords = pixels[mask] - origin
        # Preserve texel density and a filtering gutter around every chart.
        lo = np.maximum(0, np.floor(coords.min(axis=0)).astype(int) - 4)
        hi = np.minimum((WIDTH, HEIGHT), np.ceil(coords.max(axis=0)).astype(int) + 4)
        crops.append((layer, tile, ident, origin, lo, hi))
    crops.sort(key=lambda r: int(r[5][1]-r[4][1]), reverse=True)
    x, y, shelf = 0, 2 * HEIGHT, 0
    layout = []
    for layer, tile, ident, origin, lo, hi in crops:
        width, height = map(int, hi - lo)
        if x + width > 4 * WIDTH:
            x, y, shelf = 0, y + shelf, 0
        pixels[projection == ident] += np.array([x, y]) - origin - lo
        layout.append((layer, tile, tuple(lo), tuple(hi), x, y))
        x += width
        shelf = max(shelf, height)
    atlas_height = ((y + shelf + 3) // 4) * 4
    return verts, pixels / (4 * WIDTH, atlas_height), indices.ravel(), layout, atlas_height


def isolated_views(scene, folder, layout):
    objects = [o for o in scene.objects if o.type=='MESH' and not o.hide_render and o.visible_get()]
    for layer in sorted({entry[0] for entry in layout}):
        layer_dir = folder / layer
        layer_dir.mkdir(exist_ok=True)
        hidden = [o for o in objects if o.get('mapwar_atlas_layer', 'base') != layer]
        try:
            for obj in hidden:
                obj.hide_render = True
            portrait_views(scene, layer_dir)
        finally:
            for obj in hidden:
                obj.hide_render = False


def fill_chart_edges(chart, radius=8):
    """Give filtered opaque garment edges their own color beyond the silhouette."""
    filled = chart[:, :, 3] >= .78
    for _ in range(radius):
        previous = filled.copy()
        for dest, source in ((np.s_[1:, :], np.s_[:-1, :]), (np.s_[:-1, :], np.s_[1:, :]),
                             (np.s_[:, 1:], np.s_[:, :-1]), (np.s_[:, :-1], np.s_[:, 1:])):
            missing = ~filled[dest] & previous[source]
            chart[dest][missing] = chart[source][missing]
            filled[dest] |= missing
        if np.array_equal(previous, filled):
            break
    return chart


def atlas(folder, layout=(), atlas_height=2*HEIGHT, garment_layout=()):
    canvas = np.zeros((atlas_height,4*WIDTH,4),dtype=np.float32)
    for i in range(8):
        image = bpy.data.images.load(str(folder / f'view-{i}.png'),check_existing=False)
        pixels = np.empty(HEIGHT*WIDTH*4,dtype=np.float32)
        image.pixels.foreach_get(pixels)
        x,y = (i%4)*WIDTH,atlas_height-(1+i//4)*HEIGHT
        canvas[y:y+HEIGHT,x:x+WIDTH] = pixels.reshape(HEIGHT,WIDTH,4)
        bpy.data.images.remove(image)
    for layer, tile, (x0,y0), (x1,y1), x, y in layout:
        image = bpy.data.images.load(str(folder / layer / f'view-{tile}.png'),check_existing=False)
        pixels = np.empty(HEIGHT*WIDTH*4,dtype=np.float32)
        image.pixels.foreach_get(pixels)
        # Blender's pixel buffer is bottom-up, while glTF UVs and atlas rectangles are top-down.
        top = atlas_height - y
        chart = pixels.reshape(HEIGHT,WIDTH,4)[HEIGHT-y1:HEIGHT-y0,x0:x1]
        canvas[top-(y1-y0):top, x:x+x1-x0] = fill_chart_edges(chart)
        bpy.data.images.remove(image)
    for name,x,y in garment_layout:
        material_image = bpy.data.images[name]
        w,h = material_image.size
        colors = np.empty(w*h*4,dtype=np.float32)
        material_image.pixels.foreach_get(colors)
        canvas[atlas_height-y-h:atlas_height-y,x:x+w] = colors.reshape(h,w,4)
    image = bpy.data.images.new('Gameplay views',width=4*WIDTH,height=atlas_height,alpha=True)
    image.pixels.foreach_set(canvas.ravel())
    path = folder / 'atlas.png'
    image.filepath_raw, image.file_format = str(path),'PNG'
    image.save()
    return path.read_bytes()


def game_coords(array):
    a=np.asarray(array)
    return np.column_stack((a[:,0],a[:,2],-a[:,1]))


def write_glb(path, bones, attributes, indices, png, lighting=None, skirt_depth=None):
    binary=bytearray()
    doc={'asset':{'version':'2.0','generator':'Mapwar studio export'},'scene':0,
         'scenes':[{'nodes':[0,len(bones)]}],'nodes':[],'bufferViews':[],'accessors':[]}
    def view(raw):
        binary.extend(bytes(-len(binary)%4))
        doc['bufferViews'].append({'buffer':0,'byteOffset':len(binary),'byteLength':len(raw)})
        binary.extend(raw)
        return len(doc['bufferViews'])-1
    def accessor(a,kind,component,dtype):
        a=np.ascontiguousarray(a,dtype=dtype)
        entry={'bufferView':view(a.tobytes()),'componentType':component,'count':len(a),'type':kind}
        if not doc['accessors']:
            entry.update(min=a.min(axis=0).tolist(),max=a.max(axis=0).tolist())
        doc['accessors'].append(entry)
        return len(doc['accessors'])-1
    names=[b[0] for b in bones]
    pivots=game_coords([tuple(b[2]) for b in bones])
    for i,(name,parent,_) in enumerate(bones):
        p=names.index(parent) if parent else None
        doc['nodes'].append({'name':name,'translation':(pivots[i] if p is None else pivots[i]-pivots[p]).tolist()})
        if p is not None:
            doc['nodes'][p].setdefault('children',[]).append(i)
    doc['nodes'].append({'mesh':0,'skin':0})
    pos,norm,uv,joints,weights=attributes
    attrs={'POSITION':accessor(game_coords(pos),'VEC3',5126,'<f4'),'NORMAL':accessor(game_coords(norm),'VEC3',5126,'<f4'),
           'TEXCOORD_0':accessor(uv,'VEC2',5126,'<f4'),'JOINTS_0':accessor(joints,'VEC4',5121,'u1'),
           'WEIGHTS_0':accessor(weights,'VEC4',5126,'<f4')}
    if lighting is not None:
        attrs['_MAPWAR_LIGHTING']=accessor(lighting,'VEC3',5126,'<f4')
    if skirt_depth is not None:
        attrs['_MAPWAR_SKIRT']=accessor(skirt_depth,'SCALAR',5126,'<f4')
    doc['meshes']=[{'primitives':[{'attributes':attrs,'indices':accessor(indices,'SCALAR',5125,'<u4'),'material':0}]}]
    inv=np.tile(np.eye(4),(len(bones),1,1)); inv[:,3,:3]=-pivots
    doc['skins']=[{'skeleton':0,'joints':list(range(len(bones))),'inverseBindMatrices':accessor(inv,'MAT4',5126,'<f4')}]
    doc['images']=[{'mimeType':'image/png','bufferView':view(png)}]
    doc['textures']=[{'source':0}]
    doc['materials']=[{'pbrMetallicRoughness':{'baseColorTexture':{'index':0},'metallicFactor':0}}]
    doc['buffers']=[{'byteLength':len(binary)}]
    binary.extend(bytes(-len(binary)%4))
    meta=json.dumps(doc,separators=(',',':')).encode()
    meta+=b' '*(-len(meta)%4)
    raw = (struct.pack('<4sII',b'glTF',2,28+len(meta)+len(binary))+struct.pack('<I4s',len(meta),b'JSON')+meta+
           struct.pack('<I4s',len(binary),b'BIN\0')+binary)
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from CharacterMesh.publish import write_playable
    profile = path.stem.lower() if path.stem.lower() in ('lumen','nox') else Path(bpy.data.filepath).stem.lower()
    write_playable(path,raw,profile)


if __name__=='__main__':
    destination,folder=[Path(arg).resolve() for arg in sys.argv[sys.argv.index('--')+1:]]
    folder.mkdir(parents=True,exist_ok=True)
    scene=bpy.context.scene
    rig=next(o for o in scene.objects if o.type=='ARMATURE')
    rig.data.pose_position='REST'
    bpy.context.view_layer.update()
    views=portrait_views(scene,folder)
    bones,lookup=skeleton(rig)
    face_roles=[]
    lighting=[] if any(o.get('mapwar_light_role') for o in scene.objects) else None
    skirt_depth=[] if any(o.get('mapwar_skirt_span') for o in scene.objects) else None
    garment_charts={}
    positions,normals,weights,joints,faces=extract(scene,lookup,face_roles,lighting,skirt_depth,garment_charts)
    selected,uv,indices=project_mesh(positions,normals,faces,views)
    layout,atlas_height=[],2*HEIGHT
    if any(revealed for _,revealed in face_roles):
        vertices,uv,indices,layout,atlas_height=reveal_surfaces(positions[selected],uv,indices,views,face_roles)
        selected=selected[vertices]
        isolated_views(scene,folder,layout)
    garment_layout=[]
    if garment_charts:
        sys.path.insert(0,str(Path(__file__).resolve().parent))
        from garment_charts import place
        verts,uv,indices,atlas_height,garment_layout=place(uv,indices,garment_charts,(4*WIDTH,atlas_height))
        selected=selected[verts]
    write_glb(destination,bones,(positions[selected],normals[selected],uv,joints[selected],weights[selected]),indices,
              atlas(folder,layout,atlas_height,garment_layout),np.asarray(lighting)[selected] if lighting is not None else None,
              np.asarray(skirt_depth)[selected] if skirt_depth is not None else None)
    print('Exported',destination,flush=True)
