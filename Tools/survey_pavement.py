"""Read traffic surfaces once for the street mesh, walking heights and pavement texture."""

import numpy as np
import mapbox_earcut
import shapely
from lxml import etree
from PIL import Image, ImageChops, ImageDraw, ImageOps
from scipy import ndimage
from survey_buildings import GID, emit_surfaces, triangulate


def clip_triangle(triangle):
    """Clip in XYZ, including vertical curb faces with zero projected area."""
    points = triangle
    for axis in (0, 1):
        for sign in (-1, 1):
            inside = points[:, axis] * sign <= 250
            if inside.all():
                continue
            if not inside.any():
                return
            new = []
            for a, b, keep, following in zip(points, np.roll(points, -1, axis=0), inside, np.roll(inside, -1)):
                if keep:
                    new.append(a)
                if keep != following:
                    p = a + (b-a) * ((sign*250-a[axis]) / (b[axis]-a[axis]))
                    p[axis] = sign*250
                    new.append(p)
            points = np.asarray(new)
    for i in range(1, len(points)-1):
        yield points[[0, i, i+1]]


def read(sources, location, appearance=None, photo_sources=None):
    triangles, areas = [], []
    seen = set()
    for source in sources:
        root = etree.parse(str(source.local()), etree.XMLParser(huge_tree=True))
        polygons = {p.get(GID): p for p in root.iterfind(".//{*}Polygon") if p.get(GID)}
        colors = {}
        for material in root.iterfind(".//{*}X3DMaterial"):
            rgb = material.findtext("{*}diffuseColor")
            if rgb:
                tint = tuple(round(255*np.clip(float(c), 0, 1)) for c in rgb.split())
                colors.update((t.text.lstrip("#"), tint) for t in material.findall("{*}target") if t.text)
        textured = {t.get("uri", "").lstrip("#") for t in root.iterfind(".//{*}ParameterizedTexture/{*}target")}
        selected = {}
        def collect(feature, lod, label):
            geom = feature.find(f"{{*}}lod{lod}MultiSurface")
            if geom is None:
                return
            faces = list(geom.iterfind(".//{*}Polygon"))
            for member in geom.iterfind(".//{*}surfaceMember"):
                href = member.get("{http://www.w3.org/1999/xlink}href", "")
                if href.startswith("#") and href[1:] in polygons:
                    faces.append(polygons[href[1:]])
            for face in faces:
                key = (lod, face.get(GID) or face)
                if key in seen:
                    continue
                seen.add(key)
                rings = []
                for loop in face.findall("{*}exterior/{*}LinearRing") + face.findall("{*}interior/{*}LinearRing"):
                    text = loop.findtext("{*}posList") or " ".join(p.text for p in loop.findall("{*}pos"))
                    xyz = np.fromstring(text, sep=" ").reshape(-1, 3)
                    if len(xyz) and np.array_equal(xyz[0], xyz[-1]):
                        xyz = xyz[:-1]
                    if len(xyz) < 3:
                        break
                    xy = np.column_stack(((xyz[:,1]-location.lon)*location.lon_scale, (xyz[:,0]-location.lat)*110950))
                    if not rings and (np.any(xy.min(axis=0)>250) or np.any(xy.max(axis=0)<-250)):
                        break
                    rings.append(np.column_stack((xy, xyz[:,2])))
                if not rings:
                    continue
                xy_rings = [r[:,:2] for r in rings]
                if label:
                    areas.append((label, xy_rings))
                face_id = face.get(GID)
                if appearance is not None and (label or face_id in colors):
                    material = feature.findtext("{*}surfaceMaterial", "")
                    if not material and label == 2 and etree.QName(feature).localname == "TrafficArea":
                        material = "unclassified sidewalk"
                    appearance.append((label, xy_rings, material, colors.get(face_id)))
                if face_id in textured and (face_id not in selected or selected[face_id][1] < lod):
                    selected[face_id] = (face, lod)
                if lod == 3:
                    result = triangulate(rings)
                    if result is not None:
                        points, indices, _ = result
                        for tri in points[indices].reshape(-1,3,3):
                            triangles.extend(clip_triangle(tri))
        for road in root.iterfind(".//{*}Road"):
            # The Road's aggregate often references the same polygons as its classified areas.
            for tag in ("TrafficArea", "AuxiliaryTrafficArea"):
                for section in road.iterfind(".//{*}"+tag):
                    code = section.findtext("{*}function", "")
                    label = (2 if code.startswith("2") else 1) if tag=="TrafficArea" else {
                        "5000":4, "5010":4, "5020":4, "2000":3}.get(code,2)
                    lod = 3 if section.find("{*}lod3MultiSurface") is not None else 2
                    collect(section, lod, label)
            collect(road, 3, 0)
            if (textured or colors) and road.find("{*}lod3MultiSurface") is None:
                collect(road, 2, 0)
                if road.find("{*}lod2MultiSurface") is None:
                    collect(road, 1, 0)
        if selected and photo_sources is not None:
            photo_sources.append((source, root, selected))
    return np.asarray(triangles, dtype="<f4").reshape(-1,3,3), areas


def street_vertices(triangles):
    triangles = np.asarray(triangles).reshape(-1,3,3)
    normals = np.cross(triangles[:,1]-triangles[:,0], triangles[:,2]-triangles[:,0])
    lengths = np.linalg.norm(normals, axis=1)
    keep = lengths > 1e-8
    triangles = triangles[keep].copy()
    normals = normals[keep] / lengths[keep,None]
    down = normals[:,2] < -1e-6
    triangles[down] = triangles[down][:,[0,2,1]]
    normals[down] *= -1
    uv = triangles[:,:,:2] * [1/500,-1/500] + .5
    return np.concatenate((triangles, uv, np.broadcast_to(normals[:,None,:], triangles.shape)), axis=2).astype("<f4").reshape(-1,8)


def placement_height(survey, altitude):
    """Intersect the tree or pole centre with the local street surface."""
    if not len(survey):
        return altitude
    faces = survey.astype(float)
    normals = np.cross(faces[:,1]-faces[:,0], faces[:,2]-faces[:,0])
    keep = abs(normals[:,2]) > .15 * np.linalg.norm(normals, axis=1)
    faces, normals = faces[keep], normals[keep]
    index = shapely.STRtree(shapely.polygons(faces[:,:,:2]))

    def height(x, y):
        ground = altitude(x, y)
        hits = index.query(shapely.Point(x, y), predicate="intersects")
        if len(hits):
            points, n = faces[hits,0], normals[hits]
            z = points[:,2] - (([x,y]-points[:,:2])*n[:,:2]).sum(axis=1)/n[:,2]
            nearest = z[np.argmin(abs(z-ground))]
            if nearest-ground < 2.0:
                return float(nearest)
        return ground
    return height


def pavement_mesh(base, survey, ground):
    """Replace covered terrain triangles. Join the remaining DEM to the surveyed rim."""
    if not len(survey):
        return base
    surfaces = street_vertices(survey)
    tops = surfaces.reshape(-1,3,8)
    tops = tops[tops[:,0,7] > 1e-5,:,:3].astype(float)
    centers = tops.mean(axis=1)
    terrain_z = ndimage.map_coordinates(ground, [(249-centers[:,1])/2,(centers[:,0]+249)/2],
                                        order=1, mode="nearest")
    # Leave terrain underneath a raised deck where a player can walk below it.
    tops = tops[centers[:,2] - terrain_z < 2.0]
    if not len(tops):
        return np.concatenate((base, surfaces))
    top_polys = shapely.polygons(tops[:,:,:2])
    top_index = shapely.STRtree(top_polys)
    cover = shapely.union_all(top_polys)
    shapely.prepare(cover)
    cells = base.reshape(-1,3,8)
    polys = shapely.polygons(cells[:,:,:2])
    touched = shapely.intersects(cover, polys)
    edge = np.flatnonzero(touched & ~shapely.covers(cover, polys))
    # Restrict each overlay to a small block of streets rather than the entire city polygon.
    blocks = np.floor((cells[edge,0,:2] + 250) / 24).astype(int)
    groups = blocks[:,0] + 22*blocks[:,1]
    scraps = []
    for group in np.unique(groups):
        ids = edge[groups==group]
        bounds = shapely.box(*shapely.total_bounds(polys[ids]))
        local = shapely.intersection(cover, bounds)
        fragments = shapely.difference(polys[ids], local)
        for cell_id, fragment in zip(ids, fragments):
            for poly in shapely.get_parts(fragment):
                if poly.geom_type != "Polygon" or poly.area < 1e-10:
                    continue
                rings = [np.asarray(r.coords)[:-1,:2] for r in (poly.exterior, *poly.interiors)]
                xy = np.concatenate(rings)
                indices = mapbox_earcut.triangulate_float64(xy, np.cumsum([len(r) for r in rings], dtype=np.uint32))
                cell = cells[cell_id,:,:3].astype(float)
                # Outside the surveyed rim retain the original terrain triangle's plane.
                normal = np.cross(cell[1]-cell[0], cell[2]-cell[0])
                z = cell[0,2] - (xy-cell[0,:2]) @ normal[:2] / normal[2]
                scraps.append(np.column_stack((xy,z))[indices])
    batches = [cells[~touched].reshape(-1,8), surfaces]
    if scraps:
        xyz = np.concatenate(scraps)
        i,j = top_index.query(shapely.points(xyz[:,:2]), predicate="dwithin", distance=.00002)
        faces = tops[j]
        normals = np.cross(faces[:,1]-faces[:,0], faces[:,2]-faces[:,0])
        z = faces[:,0,2] - np.sum((xyz[i,:2]-faces[:,0,:2])*normals[:,:2], axis=1)/normals[:,2]
        # At a shared vertical edge select the side nearest the adjoining terrain.
        order = np.argsort(-abs(z-xyz[i,2]), kind="stable")
        xyz[i[order],2] = z[order]
        batches.append(street_vertices(xyz))
    return np.concatenate(batches)


def road_photos(street, sources, location, full, first, ground_origin):
    """Transfer native CityGML UVs to the same triangles used for walking."""
    if not sources:
        return street, [], 0
    cells = street.reshape(-1,3,8)
    shapes = shapely.polygons(cells[:,:,:2])
    index = shapely.STRtree(shapes)
    remaining, additions, sheets = {}, [], []
    used = 0
    for source, root, selected in sources:
        # LOD1/2 road polygons are planimetric. LOD3 can include separate decks.
        for lod in sorted({v[1] for v in selected.values()}, reverse=True):
            faces = {key:(poly, -ground_origin, key) for key,(poly,level) in selected.items() if level == lod}
            batches, _ = emit_surfaces(root, faces, source, full, location, first+len(sheets))
            sheets.append(batches[0][:0])
            for batch in batches[1:]:
                result = []
                for tri in batch.reshape(-1,3,8).astype(float):
                    xy = tri[:,:2]
                    outline = shapely.Polygon(xy)
                    if outline.area < 1e-8:
                        continue
                    inv = np.linalg.inv(xy[1:]-xy[0])
                    for i in index.query(outline, predicate="intersects"):
                        if cells[i,0,7] < .01:
                            continue
                        surface = remaining.get(i, shapes[i])
                        patch = surface.intersection(outline)
                        if patch.area < 1e-8:
                            continue
                        cell = cells[i].astype(float)
                        basis = np.linalg.inv(cell[1:,:2]-cell[0,:2])
                        center = np.asarray(patch.representative_point().coords[0])
                        z = cell[0,2]+(center-cell[0,:2]) @ basis @ (cell[1:,2]-cell[0,2])
                        if lod == 3 and abs(z-(tri[0,2]+(center-xy[0]) @ inv @ (tri[1:,2]-tri[0,2]))) > .05:
                            continue
                        for points in polygon_triangles(patch):
                            verts = cell[0]+(points-cell[0,:2]) @ basis @ (cell[1:]-cell[0])
                            verts[:,3:5] = tri[0,3:5]+(points-xy[0]) @ inv @ (tri[1:,3:5]-tri[0,3:5])
                            result.append(verts)
                            # Retain these triangles in batch zero for StreetFloor, drawn by the photo section.
                            contact = verts.copy()
                            contact[:,3] = -2
                            additions.append(contact)
                        remaining[i] = surface.difference(outline)
                rows = np.concatenate(result).astype("<f4") if result else batch[:0]
                sheets.append(rows)
                used += len(rows)//3
    for i, surface in remaining.items():
        cell = cells[i].astype(float)
        basis = np.linalg.inv(cell[1:,:2]-cell[0,:2])
        for points in polygon_triangles(surface):
            additions.append(cell[0]+(points-cell[0,:2]) @ basis @ (cell[1:]-cell[0]))
    if additions:
        keep = np.ones(len(cells), dtype=bool)
        keep[list(remaining)] = False
        street = np.concatenate([cells[keep].reshape(-1,8), *additions]).astype("<f4")
    return street, sheets, used


def polygon_triangles(geometry):
    for poly in shapely.get_parts(geometry):
        if poly.geom_type != "Polygon" or poly.area < 1e-10:
            continue
        rings = [np.asarray(r.coords)[:-1] for r in (poly.exterior, *poly.interiors)]
        xy = np.concatenate(rings)
        indices = mapbox_earcut.triangulate_float64(xy, np.cumsum([len(r) for r in rings], dtype=np.uint32))
        yield xy[indices]


def markings(feature, code, location):
    label = 6 if code.startswith("1") else {"5610":7, "5620":7, "7100":8, "8150":9}.get(code)
    guide = None
    if label == 9:
        description = " ".join([feature.findtext("{*}name", ""), *feature.xpath(
            "./*[local-name()='stringAttribute']/*[local-name()='value']/text()")])
        if "点状" in description or "警告ブロック" in description:
            label = 11
        elif "線状" in description or "誘導ブロック" in description:
            path = feature.findtext("{*}lod0Geometry/.//{*}LineString/{*}posList")
            if path:
                guide = location.ring(path)
                label = 10 if len(guide) >= 2 else 9
    if label:
        for poly in feature.iterfind("{*}lod3Geometry/.//{*}Polygon"):
            exterior = poly.findtext("{*}exterior/.//{*}posList")
            if not exterior:
                continue
            xy = location.ring(exterior)
            if (xy.min(axis=0)>250).any() or (xy.max(axis=0)<-250).any():
                continue
            holes = [location.ring(p.text) for p in poly.findall("{*}interior/.//{*}posList")]
            yield label, [xy, *holes], guide

def paint_rings(image, rings, fill):
    w, h = image.size
    paths = [ring * [w/500, -h/500] + [w/2, h/2] for ring in rings]
    if len(paths) == 1:
        ImageDraw.Draw(image).polygon(list(map(tuple, paths[0])), fill=fill)
        return
    left, top = np.maximum(0, np.floor(paths[0].min(axis=0))).astype(int)
    right, bottom = np.minimum([w,h], np.ceil(paths[0].max(axis=0))+1).astype(int)
    if right <= left or bottom <= top:
        return
    mask = Image.new("1", (right-left, bottom-top))
    draw = ImageDraw.Draw(mask)
    for i, path in enumerate(paths):
        draw.polygon(list(map(tuple, path-[left,top])), fill=int(i==0))
    image.paste(fill, (left,top,right,bottom), mask)


def paving_direction(mask, segments):
    empty = Image.new("L", mask.size)
    if not mask.getbbox():
        return empty
    # A direction varies at a bend. Retain the full-resolution mask for the edges.
    size = min(1000, mask.width)
    small = mask.resize((size,size), Image.Resampling.BOX)
    rows, cols = np.nonzero(np.asarray(small))
    if not segments or not len(rows):
        return empty
    segments = np.asarray(segments)
    xy = np.column_stack(((cols+.5)/size-.5, .5-(rows+.5)/size))*500
    nearest = shapely.STRtree(shapely.linestrings(segments)).nearest(shapely.points(xy))
    delta = segments[:,1]-segments[:,0]
    angle = np.mod(np.arctan2(-delta[:,1],delta[:,0]), np.pi) / np.pi
    # Store the axis as sRGB for a regular UE colour sampler. It decodes to [0,1].
    encoded = np.where(angle <= .0031308, 12.92*angle, 1.055*angle**(1/2.4)-.055)
    result = np.zeros((size,size), np.uint8)
    result[rows,cols] = np.rint(encoded[nearest]*255).astype(np.uint8)
    return Image.fromarray(result).resize(mask.size, Image.Resampling.NEAREST)


def apply(street, areas, markings, imagery):
    colors = {1:(80,81,80), 2:(151,144,131), 3:(181,178,163), 4:(91,94,70),
              6:(213,211,193), 7:(65,64,61), 8:(73,73,69), 9:(190,155,73)}
    materials = {"1000":colors[1], "1010":colors[1], "1020":colors[1], "1030":colors[1],
                 "2000":(164,161,151), "3000":(135,125,113), "4000":colors[2],
                 "5000":(144,126,99), "6000":(142,115,86)}
    blocks = Image.new("L", street.size)
    outlines, guides = [], []
    guide_mask = Image.new("L", street.size)
    pattern = Image.new("L", street.size)
    paint_mask = Image.new("L", street.size)
    for label, rings, material, tint in areas:
        rgb = tint or materials.get(material) or colors.get(label)
        if rgb is not None:
            paint_rings(street, rings, rgb)
        pavers = material in ("unclassified sidewalk", "4000")
        paint_rings(blocks, rings, 255 if pavers else 0)
        if pavers:
            shape = shapely.Polygon(rings[0], rings[1:])
            if not shape.is_valid:
                shape = shapely.make_valid(shape)
            outlines.extend(p for p in shapely.get_parts(shape) if p.geom_type == "Polygon" and p.area)
    for label, rings, guide in markings:
        paint_rings(street, rings, colors.get(label, colors[9]))
        if label == 6:
            paint_rings(paint_mask, rings, 255)
        paint_rings(blocks, rings, 255 if label in (10,11) else 0)
        paint_rings(pattern, rings, {10:128, 11:255}.get(label,0))
        paint_rings(guide_mask, rings, 255 if label==10 else 0)
        if label==10:
            guides.extend(zip(guide[:-1], guide[1:]))
    if imagery is not None:
        photo, coverage = imagery
        street = Image.composite(photo, street, coverage)
        blocks = ImageChops.multiply(blocks, ImageOps.invert(coverage))
        if paint_mask.getbbox():
            # Air photos can predate a crossing or hide it in shade. Retain measured paint
            # outlines while preserving the photograph's colour variation inside the stripe.
            ink = ImageChops.screen(street, Image.new("RGB",street.size,(173,169,149)))
            street.paste(ink, mask=ImageChops.multiply(paint_mask,coverage))
    # 8150 alone identifies a tactile block, not a direction or a warning pattern.
    segments = []
    if blocks.getbbox():
        # Discard internal triangle edges before inferring the local pavement axis.
        for poly in shapely.get_parts(shapely.union_all(outlines, grid_size=.002)):
            if poly.geom_type == "Polygon":
                for ring in (poly.exterior, *poly.interiors):
                    points = np.asarray(ring.simplify(.12).coords)
                    segments.extend(zip(points[:-1], points[1:]))
    direction = paving_direction(blocks, segments)
    if guides:
        direction.paste(paving_direction(guide_mask, guides), mask=guide_mask)
    return street, Image.merge("RGB", (direction, blocks, pattern))
