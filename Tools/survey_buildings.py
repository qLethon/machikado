"""Convert PLATEAU exterior and indoor surfaces, preserving their photographic UVs."""

import shutil
import time
from array import array
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import urljoin

import mapbox_earcut
import numpy as np
import requests
from pathlib import Path
from district_sources import fetch
from lxml import etree
from PIL import Image
from scipy.spatial import cKDTree
from shapely.geometry import Polygon
from shapely.ops import unary_union


GID = "{http://www.opengis.net/gml}id"
HREF = "{http://www.w3.org/1999/xlink}href"
ATLAS = 4096


def make_atlases(images, file, source, first):
    cache = file.folder
    source.mkdir(parents=True, exist_ok=True)
    if not images:
        return {}
    for name in images:
        if not name or Path(name).is_absolute() or not (cache / name).resolve().is_relative_to(cache.resolve()):
            raise ValueError(f"Invalid CityGML image reference: {name!r}")
    missing = [name for name in images if not (cache / name).is_file()]
    if missing:
        def download(name):
            (cache / name).parent.mkdir(parents=True, exist_ok=True)
            for attempt in range(4):
                try:
                    return fetch(urljoin(file.url, name), cache / name)
                except requests.RequestException:
                    if attempt == 3:
                        raise
                    time.sleep(2**attempt)

        with ThreadPoolExecutor(max_workers=8) as workers:
            list(workers.map(download, missing))

    placements = {}
    index = first + 1  # First sheet holds the survey material colours.
    small = []
    for name in sorted(images):
        path = cache / name
        with Image.open(path) as im:
            w, h = im.size
            if max(w, h) < 2048:
                small.append((name, w, h))
                continue
            if im.format in ("JPEG", "PNG"):
                suffix = "jpg" if im.format == "JPEG" else "png"
                shutil.copyfile(path, source / f"Kannai_{index}.{suffix}")
            else:
                im.convert("RGB").save(source / f"Kannai_{index}.png", compress_level=1)
        placements[name] = (index, 0, 0, 1, 1)
        index += 1

    # Keep small photos at one texel per source pixel. Only allocate the occupied
    # part of each sheet, including the border needed for bilinear filtering.
    page = []
    x = y = row = 0
    pad = 4

    def save_sheet():
        width = max(left + w + 2*pad for _, left, _, w, h in page)
        height = max(top + h + 2*pad for _, _, top, w, h in page)
        sheet = Image.new("RGB", (width, height), (110, 109, 105))
        for name, left, top, w, h in page:
            with Image.open(cache / name) as im:
                padded = np.pad(np.asarray(im.convert("RGB")), ((pad, pad), (pad, pad), (0, 0)), "edge")
            sheet.paste(Image.fromarray(padded), (left, top))
            placements[name] = (index, (left + pad) / width, (top + pad) / height, w / width, h / height)
        sheet.save(source / f"Kannai_{index}.png", compress_level=1)

    for name, w, h in sorted(small, key=lambda item: (-item[2], -item[1], item[0])):
        if x + w + 2 * pad > ATLAS:
            x, y, row = 0, y + row, 0
        if y + h + 2 * pad > ATLAS:
            save_sheet()
            index += 1
            page.clear()
            x = y = row = 0
        page.append((name, x, y, w, h))
        x += w + 2 * pad
        row = max(row, h + 2 * pad)
    if page:
        save_sheet()
    return placements


def triangulate(rings):
    if any(len(r) < 3 for r in rings):
        return None
    pts = rings[0]
    if len(pts) == 3 and len(rings) == 1:
        indices = np.array([0, 1, 2])
        normal = np.cross(pts[1] - pts[0], pts[2] - pts[0])
    else:
        # The dominant-axis projection works for vertical walls and sloped roofs.
        normal = np.cross(pts - pts[0], np.roll(pts, -1, axis=0) - pts[0]).sum(axis=0)
        pts = np.concatenate(rings)
        axis = int(np.argmax(np.abs(normal)))
        uv = pts[:, [(axis + 1) % 3, (axis + 2) % 3]]
        ends = np.cumsum([len(r) for r in rings], dtype=np.uint32)
        indices = mapbox_earcut.triangulate_float64(uv, ends).reshape(-1, 3)
        if normal[axis] < 0:
            indices = indices[:, [0, 2, 1]]
        indices = indices.ravel()
    length = np.linalg.norm(normal)
    if length < 1e-9:
        return None
    return pts, indices, normal / length


def texture_fragments(triangle, mode):
    """Split at image edges before addressing UVs, keeping XYZ and UV interpolated together."""
    pieces = [triangle]
    repeat = mode in ("wrap", "mirror")
    for axis in (3, 4):
        divided = []
        for poly in pieces:
            low, high = poly[:, axis].min(), poly[:, axis].max()
            cuts = range(int(np.floor(low)) + 1, int(np.ceil(high))) if repeat else (0, 1)
            for cut in cuts:
                if not low < cut < high:
                    continue
                left, right = [], []
                for a, b in zip(poly, np.roll(poly, -1, axis=0)):
                    x, y = a[axis], b[axis]
                    if x <= cut:
                        left.append(a)
                    if x >= cut:
                        right.append(a)
                    if x < cut < y or y < cut < x:
                        edge = a + (b-a) * ((cut-x)/(y-x))
                        edge[axis] = cut
                        left.append(edge)
                        right.append(edge)
                divided.append(np.array(left))
                poly = np.array(right)
            divided.append(poly)
        pieces = divided
    for poly in pieces:
        uv = poly[:, 3:5]
        center = uv.mean(axis=0)
        covered = (center >= 0).all() and (center <= 1).all()
        if repeat:
            tile = np.floor(center)
            uv -= tile
            if mode == "mirror":
                uv[:] = np.where(tile.astype(int) % 2, 1 - uv, uv)
        elif mode == "clamp":
            np.clip(uv, 0, 1, out=uv)
        # Each piece is convex because it is a triangle intersected with half-planes.
        for i in range(1, len(poly)-1):
            yield poly[[0, i, i+1]], covered or repeat or mode == "clamp"


def foundation(ring, altitude, vertices, interior=False):
    # Ground faces in a surveyed building can stay level over a sloping parcel.
    # Follow their original rim and extend only the exposed portion down to the terrain.
    xy = ring[:, :2] - ring[0, :2]
    signed_area = np.sum(xy[:-1, 0]*xy[1:, 1] - xy[1:, 0]*xy[:-1, 1])
    if (signed_area < 0) != interior:
        ring = ring[::-1]
    for a,b in zip(ring, ring[1:]):
        dx, dy = b[:2]-a[:2]
        length = np.hypot(dx,dy)
        if length < .01:
            continue
        rim = np.linspace(a,b, int(np.ceil(length/2))+1)
        base = np.array([altitude(x,y) for x,y,_ in rim])
        normal = (dy/length, -dx/length, 0)
        for i in np.flatnonzero(np.maximum(rim[:-1,2]-base[:-1], rim[1:,2]-base[1:]) > .04):
            quad = []
            for j, lower in ((i,True),(i+1,True),(i+1,False),(i,False)):
                x,y,z = rim[j]
                level = min(z, base[j]-.2) if lower else z
                quad.append((x,y,level,j/2,(z-level)/4,*normal))
            vertices.extend(quad[j] for j in (0,1,2,0,2,3))


def members(feature, property_name, by_id):
    """Read inlined feature properties and local CityGML references."""
    for prop in feature.findall("{*}" + property_name):
        ref = prop.get(HREF, "")
        if by_id is not None and ref.startswith("#"):
            child = by_id.get(ref[1:])
            if child is not None:
                yield child
        else:
            yield from (child for child in prop if isinstance(child.tag, str))


def face_geometry(feature, properties, by_id):
    nodes = [node for name in properties for node in feature.findall("{*}" + name)]
    if by_id is None:
        return [poly for node in nodes for poly in node.iterfind(".//{*}Polygon")]
    # lod4Solid often references the exact bounding faces, sometimes via
    # OrientableSurface/baseSurface. The semantic polygons own the source UVs.
    seen, faces = set(), []
    pending = nodes[::-1]
    while pending:
        node = pending.pop()
        if node in seen or not isinstance(node.tag,str):
            continue
        seen.add(node)
        if etree.QName(node).localname == "Polygon":
            faces.append(node)
            continue
        ref = node.get(HREF, "")
        if ref.startswith("#") and ref[1:] in by_id:
            pending.append(by_id[ref[1:]])
        pending.extend(reversed(node))
    return faces


def exterior_geometry(feature, by_id=None):
    """Choose the most detailed exterior actually encoded on this feature."""
    boundaries = list(members(feature, "boundedBy", by_id))
    for lod in (4, 3, 2, 1):
        multi = (f"lod{lod}MultiSurface",)
        surfaces = face_geometry(feature, multi, by_id)
        ground = []
        for boundary in boundaries:
            faces = face_geometry(boundary, multi, by_id)
            surfaces.extend(faces)
            if etree.QName(boundary).localname == "GroundSurface":
                ground.extend(faces)
            for opening in members(boundary, "opening", by_id):
                surfaces.extend(face_geometry(opening, multi, by_id))
        # A solid often references the boundary polygons above, but some tiles
        # store polygons inline. Retain those too. Installations use lodNGeometry.
        surfaces.extend(face_geometry(feature, (f"lod{lod}Solid", f"lod{lod}Geometry"), by_id))
        if surfaces:
            return lod, list(dict.fromkeys(surfaces)), ground
    return 0, [], []


def building_geometry(building, by_id=None, face_lods=None):
    lod, surfaces, ground = exterior_geometry(building, by_id)
    if face_lods is not None and lod >= 3:
        face_lods.update(dict.fromkeys(surfaces, lod))
    parts = [building_geometry(part, by_id, face_lods) for part in members(building, "consistsOfBuildingPart", by_id)]
    parts = [part for part in parts if part[0]]
    # Parts can carry detailed shells while the parent has a coarse aggregate solid.
    if parts and all(level >= lod for level, _, _ in parts):
        lod = max(level for level, _, _ in parts)
        surfaces = [poly for _, shell, _ in parts for poly in shell]
        ground = [poly for _, _, base in parts for poly in base]
    for installation in members(building, "outerBuildingInstallation", by_id):
        _, attached, _ = exterior_geometry(installation, by_id)
        surfaces.extend(attached)
    return lod, surfaces, ground


def polygon_rings(poly, by_id):
    """Read every ring or skip the polygon. Dropping a bad inner ring would fill its opening."""
    exterior = poly.find("{*}exterior")
    if exterior is None:
        return []
    rings = []
    for edge in (exterior, *poly.findall("{*}interior")):
        loop = edge.find("{*}LinearRing")
        if loop is None and by_id is not None:
            ref = edge.get(HREF, "")
            if ref.startswith("#"):
                loop = by_id.get(ref[1:])
        if loop is None or etree.QName(loop).localname != "LinearRing":
            return []
        coords = loop.findtext("{*}posList")
        if not coords:
            positions = [p.text or "" for p in loop.findall("{*}pos")]
            if not positions or any(len(p.split()) != 3 for p in positions):
                return []
            coords = " ".join(positions)
        try:
            values = np.fromstring(coords.strip(), sep=" ")
        except ValueError:
            return []
        if len(values) < 9 or len(values) % 3 or not np.isfinite(values).all():
            return []
        llh = values.reshape(-1, 3)
        if len(llh) == 3 and np.array_equal(llh[0], llh[-1]):
            return []
        rings.append((loop, llh))
    return rings


def metric_rings(poly, location, by_id):
    loops, rings = [], []
    for loop, llh in polygon_rings(poly, by_id):
        if np.array_equal(llh[0], llh[-1]):
            llh = llh[:-1]
        loops.append(loop)
        rings.append(np.column_stack(((llh[:,1]-location.lon)*location.lon_scale,
                                      (llh[:,0]-location.lat)*110950, llh[:,2])))
    return loops, rings


def door_linings(door_panels, wall_faces, location, by_id=None):
    """Recognize the back of a tagged door when a Room calls it an InteriorWallSurface."""
    if not door_panels or not wall_faces:
        return set()
    walls = []
    for face in wall_faces:
        _, rings = metric_rings(face, location, by_id)
        if rings:
            walls.append((face, rings))
    if not walls:
        return set()
    lows = np.array([rings[0].min(axis=0) for _, rings in walls])
    highs = np.array([rings[0].max(axis=0) for _, rings in walls])
    linings = set()
    for panels in door_panels:
        rings = [r for p in panels if (r := metric_rings(p, location, by_id)[1])]
        if not rings:
            continue
        # Project onto the main upright face of the surveyed door. A door
        # may consist of many coplanar triangles and have holes of its own.
        normals = [np.cross(r[0]-r[0][0], np.roll(r[0], -1, axis=0)-r[0][0]).sum(axis=0) for r in rings]
        i = max(range(len(normals)), key=lambda j: np.linalg.norm(normals[j][:2]))
        normal = normals[i]
        width = np.linalg.norm(normal[:2])
        if width < 1e-6 or abs(normal[2]) > .2*width:
            continue
        normal = normal[:2] / width
        horizontal = normal[::-1] * [1, -1]
        origin = rings[i][0][0]

        def projection(loops):
            projected = [np.column_stack(((r[:,:2]-origin[:2])@horizontal, r[:,2]-origin[2])) for r in loops]
            return Polygon(projected[0], projected[1:]).buffer(0)

        faces = [projection(r) for r in rings if np.max(np.abs((r[0][:,:2]-origin[:2])@normal)) < .08]
        aperture = unary_union(faces)
        if aperture.area < .01:
            continue
        vertices = np.concatenate([r[0] for r in rings])
        # Inner and outer finishes have independent survey errors. Only consider
        # entire parallel panels within one wall's thickness and the door outline.
        near = (highs >= vertices.min(axis=0)-.65) & (lows <= vertices.max(axis=0)+.65)
        outline = aperture.buffer(.08)
        matching = {}
        for j in np.flatnonzero(near.all(axis=1)):
            p, loops = walls[j]
            depth = (loops[0][:,:2]-origin[:2])@normal
            if np.abs(depth).max() > .65 or np.ptp(depth) > .05:
                continue
            panel = projection(loops)
            if panel.area > .001 and outline.covers(panel):
                matching[p] = panel
        # A small switch, sign or sliver opposite a door does not identify
        # the inner face. Several split leaves/panels may together match it.
        if matching and unary_union(list(matching.values())).intersection(aperture).area >= .85*aperture.area:
            linings.update(matching)
    return linings


def indoor_geometry(building, by_id, location):
    indoor, doors = {}, set()
    visited, parts = set(), [building]
    while parts:
        part = parts.pop()
        if part in visited:
            continue
        visited.add(part)
        parts.extend(members(part, "consistsOfBuildingPart", by_id))
        rooms = list(members(part, "interiorRoom", by_id))
        room_faces = {}
        virtual = set()
        room_walls = []
        for room in rooms:
            _, faces, _ = exterior_geometry(room, by_id)
            room_faces.update(dict.fromkeys(faces))
            walls = []
            for bound in members(room, "boundedBy", by_id):
                if etree.QName(bound).localname == "ClosureSurface":
                    virtual.update(face_geometry(bound, ("lod4MultiSurface",), by_id))
                elif etree.QName(bound).localname == "InteriorWallSurface":
                    walls.extend(face_geometry(bound, ("lod4MultiSurface",), by_id))
                for opening in members(bound, "opening", by_id):
                    if etree.QName(opening).localname == "Door":
                        virtual.update(face_geometry(opening, ("lod4MultiSurface",), by_id))
            room_walls.append(walls)
        if not room_faces:
            continue
        for owner in (part, *rooms):
            for prop in ("interiorBuildingInstallation", "roomInstallation", "interiorFurniture"):
                for item in members(owner, prop, by_id):
                    _, faces, _ = exterior_geometry(item, by_id)
                    room_faces.update(dict.fromkeys(faces))
        door_panels = []
        for bound in members(part, "boundedBy", by_id):
            # ClosureSurface closes a model volume mathematically; it has no
            # physical wall. Window and ordinary wall surfaces remain solid.
            if etree.QName(bound).localname == "ClosureSurface":
                doors.update(face_geometry(bound, ("lod4MultiSurface","lod3MultiSurface"), by_id))
            for opening in members(bound, "opening", by_id):
                if etree.QName(opening).localname == "Door":
                    panels = face_geometry(opening, ("lod4MultiSurface","lod3MultiSurface"), by_id)
                    doors.update(panels)
                    door_panels.append(panels)
        for walls in room_walls:
            virtual.update(door_linings(door_panels, walls, location, by_id))
        indoor.update((face, None) for face in room_faces if face not in virtual)
        doors.update(virtual)
    return indoor, doors


def build(file, buildings, altitude, location, full, first, foundations, progress=None, audit=None,
          indoor_groups=None, minimap_buildings=None):
    root = etree.parse(str(file.local()), etree.XMLParser(huge_tree=True))
    selected = {key: p for p, _, key in buildings}
    polygons = {}
    face_groups = {}
    face_lods = {} if minimap_buildings is not None else None
    projections = {}
    emitted_lods = {}
    by_id = None
    levels = Counter()
    ground_samples = []
    for building in root.findall(".//{*}Building"):
        key = building.get(GID)
        if key not in selected:
            continue
        has_rooms = indoor_groups is not None and (building.find(".//{*}interiorRoom") is not None or
                    building.find(f".//{{*}}consistsOfBuildingPart[@{HREF}]") is not None)
        if has_rooms and by_id is None:
            by_id = {el.get(GID): el for el in root.iterfind(f".//*[@{GID}]")}
        lod, surfaces, ground_faces = building_geometry(building, by_id if has_rooms else None, face_lods)
        indoor, doors = indoor_geometry(building, by_id, location) if has_rooms else ({}, set())
        if not lod and not indoor:
            continue
        if face_lods is not None:
            face_lods.update(dict.fromkeys(indoor, 4))
        lod = 4 if indoor else lod
        if minimap_buildings is not None and lod >= 3:
            projections[key] = ([], [])  # Exterior triangles, then room-only fallback.
        ground = [r for poly in ground_faces if (r := polygon_rings(poly, by_id))]
        if ground:
            outline = ground[0][0][1]
        else:
            outlines = [r[0][1] for poly in building.iterfind(".//{*}lod1Solid/.//{*}Polygon")
                        if (r := polygon_rings(poly, by_id))]
            if not outlines:
                outlines = [r[0][1] for poly in (*surfaces, *indoor) if (r := polygon_rings(poly, by_id))]
            if not outlines:
                continue
            outline = min(outlines, key=lambda ring: np.mean(ring[:,2]))
        boundary = np.column_stack(((outline[:,1]-location.lon)*location.lon_scale,
                                    (outline[:,0]-location.lat)*110950))
        dz = np.median([altitude(x,y)-z for (x,y),z in zip(boundary,outline[:,2])]) - .06
        if ground:
            for rings in ground:
                for i, (_, llh) in enumerate(rings):
                    ring = np.column_stack(((llh[:,1]-location.lon)*location.lon_scale,
                                            (llh[:,0]-location.lat)*110950, llh[:,2]+dz))
                    foundation(ring, altitude, foundations, i > 0)
        elif surfaces:
            foundation(np.column_stack((boundary, outline[:,2]+dz)), altitude, foundations)
        p = selected[key].representative_point()
        ground_samples.append((p.x, p.y, dz))
        shell = set(surfaces)
        for poly in dict.fromkeys([*surfaces, *indoor]):
            face = poly.get(GID) or f"{key}/{len(polygons)}"
            polygons[face] = (poly, dz, key)
            if poly in doors:
                face_groups[face] = "indoor_door_batches"
            elif poly not in shell:
                face_groups[face] = "indoor_batches"
        levels[lod] += 1
    def record_surface(key, poly, pts, indices, normal, group):
        if key not in projections:
            return
        level = face_lods.get(poly, 0)
        if level > emitted_lods.get(key, 0):
            emitted_lods[key] = level
        exterior, room = projections[key]
        indoor = group == "indoor_batches"
        if abs(normal[2]) > 1e-6 and not (indoor and exterior):
            target = room if indoor else exterior
            target.append(pts[indices, :2].reshape(-1, 3, 2))

    batches, photographed = emit_surfaces(root, polygons, file, full, location, first, progress, audit,
                                          face_groups, indoor_groups, by_id,
                                          record_surface if projections else None)
    for key, lod in emitted_lods.items():
        exterior, room = projections[key]
        minimap_buildings[key] = lod, exterior or room
    keys = {key for _, _, key in polygons.values()}
    print(f"{len(keys)} detailed buildings, LOD counts {dict(levels)}", flush=True)
    return batches, keys, ground_samples, photographed


def furniture(file, ground_samples, altitude, location, full, first_slot, ground_origin, progress=None, pavement=None):
    lat, lon, metres_per_lon = location.lat, location.lon, location.lon_scale
    objects = etree.iterparse(str(file.local()), events=("end",), tag="{*}CityFurniture", huge_tree=True)
    samples = np.asarray(ground_samples)
    tree = cKDTree(samples[:, :2]) if len(samples) else None
    polygons = {}
    fixtures = Counter()
    obstacles = []
    signal_points = []
    for _, element in objects:
        member = element.getparent()
        code = element.findtext("{*}function", "")
        if pavement is not None:
            pavement(element, code)
        if not (code.startswith("3") or code in {"4010", "4020", "4200", "4800", "4810", "4820", "4900",
                                                  "8010", "8020", "8030", "8040", "8080", "8140", "8160", "9001"}):
            member.remove(element)
            continue
        for lod in (3, 2, 1, 0):
            geometry = element.find("{*}lod%dGeometry" % lod)
            if geometry is not None:
                first = geometry.find(".//{*}posList")
                if first is None:
                    first = geometry.find(".//{*}pos")
                if first is not None:
                    break
        else:
            member.remove(element)
            continue
        point = np.fromstring(first.text, sep=" ", count=3)
        x, y = (point[1] - lon) * metres_per_lon, (point[0] - lat) * 110950
        if max(abs(x), abs(y)) >= 250:
            member.remove(element)
            continue
        dz = samples[tree.query((x, y))[1], 2] if tree is not None else -ground_origin
        key = element.get(GID) or f"fixture-{len(polygons)}"
        waist = altitude(x, y) + 1.0 - dz
        lower = []
        surfaces = geometry.findall(".//{*}Polygon")
        if not surfaces:
            if code == "4900":
                signal_points.append((x, y))
            member.remove(element)
            continue
        for poly in surfaces:
            polygons[poly.get(GID) or f"{key}/{len(polygons)}"] = (poly, dz, key)
            loop = np.fromstring(poly.findtext("{*}exterior/.//{*}posList"), sep=" ").reshape(-1, 3)
            if loop[:, 2].min() <= waist <= loop[:, 2].max():
                following = np.roll(loop, -1, axis=0)
                mask = (loop[:, 2] < waist) != (following[:, 2] < waist)
                a, b = loop[mask], following[mask]
                hits = a + (b-a) * ((waist-a[:, 2])/(b[:, 2]-a[:, 2]))[:, None]
                lower.extend(((h[1]-lon)*metres_per_lon, (h[0]-lat)*110950) for h in hits)
        if lower:
            from shapely.geometry import MultiPoint
            obstacles.append(MultiPoint(lower).convex_hull.buffer(.2))
        fixtures[code] += 1
    props, _ = emit_surfaces(objects.root, polygons, file, full, location, first_slot, progress)
    print(f"{sum(fixtures.values())} surveyed street fixtures", flush=True)
    return props, obstacles, fixtures, signal_points


def ring_uvs(target, loops, rings):
    by_ring = {uv.get("ring","").lstrip("#"):uv.text or "" for uv in target.iterfind(".//{*}textureCoordinates")}
    mapped = []
    for loop, ring in zip(loops,rings):
        values = np.fromstring(by_ring.get(loop.get(GID), ""), sep=" ")
        if len(values) not in (2*len(ring), 2*(len(ring)+1)) or not np.isfinite(values).all():
            return None
        uv = values.reshape(-1,2)
        if len(uv) > len(ring) and not np.allclose(uv[0],uv[-1],rtol=0,atol=1e-8):
            return None
        mapped.append(uv[:len(ring)])
    return np.concatenate(mapped)


def emit_surfaces(root, polygons, file, full, location, first, progress=None, audit=None,
                  face_groups=None, indoor_groups=None, by_id=None, on_surface=None):
    if not polygons:
        return [], set()
    textures = {}
    for texture in root.findall(".//{*}ParameterizedTexture"):
        name = texture.findtext("{*}imageURI")
        mode = texture.findtext("{*}wrapMode", "none").strip()
        border = tuple(map(float, texture.findtext("{*}borderColor", "0 0 0 0").split())) if mode == "border" else ()
        for target in texture.findall("{*}target"):
            face = target.get("uri")[1:]
            if face in polygons:
                textures[face] = (name, target, mode, border)
    palette = [(141, 143, 141)]
    materials = {}
    for material in root.findall(".//{*}X3DMaterial"):
        targets = [t.text[1:] for t in material.findall("{*}target") if t.text[1:] in polygons]
        if not targets:
            continue
        rgb = tuple(round(255 * float(v)) for v in material.findtext("{*}diffuseColor", ".55 .55 .55").split())
        if rgb not in palette:
            palette.append(rgb)
        for face in targets:
            materials[face] = palette.index(rgb)

    borders = {}
    for face, (_, _, _, border) in textures.items():
        if border:
            alpha = border[3] if len(border) > 3 else 1.
            base = palette[materials.get(face, 0)]
            rgb = tuple(round(alpha*255*c + (1-alpha)*b) for c, b in zip(border[:3], base))
            if rgb not in palette:
                palette.append(rgb)
            borders[face] = palette.index(rgb)
    placements = make_atlases({entry[0] for entry in textures.values()}, file, full, first)
    side = max(16, int(2**np.ceil(np.log2(len(palette)) / 2)))
    swatches = np.array(palette + [palette[0]] * (side*side - len(palette)), np.uint8).reshape(side, side, 3)
    swatches = Image.fromarray(swatches).resize((16*side, 16*side), Image.Resampling.NEAREST)
    swatches.save(full / f"Kannai_{first}.png", compress_level=1)
    batches = [array("f") for _ in range(1 + max((s[0] - first for s in placements.values()), default=0))]
    slot_groups, slots = {}, {}

    def group_slot(slot, group):
        if not face_groups:
            return slot
        # A mesh section can have only one visibility/collision policy. Reuse
        # the existing section first; split only sheets shared between policies.
        pair = (slot, group)
        if pair not in slots:
            dest = slot
            if slot in slot_groups:
                dest = first + len(batches)
                original = full / f"Kannai_{slot}.png"
                if not original.is_file():
                    original = original.with_suffix(".jpg")
                shutil.copyfile(original, full / f"Kannai_{dest}{original.suffix}")
                batches.append(array("f"))
            else:
                slot_groups[slot] = group
            slots[pair] = dest
            if group is not None:
                indoor_groups[group].append(dest)
        return slots[pair]

    textured_buildings = set()
    # At most about 100 updates per input file, including very dense city meshes.
    interval = max(1, len(polygons) // 100)
    for i, (face, (poly, dz, key)) in enumerate(polygons.items()):
        group = face_groups.get(face) if face_groups else None
        if progress and i % interval == 0:
            progress(i, len(polygons))
        loops, rings = metric_rings(poly, location, by_id)
        if not rings:
            continue
        for ring in rings:
            ring[:,2] += dz
        tri = triangulate(rings)
        if tri is None:
            continue
        pts, indices, normal = tri
        if on_surface is not None and indices.size:
            on_surface(key, poly, pts, indices, normal, group)
        facade = group != "indoor_batches" and abs(normal[2]) < .75
        record = audit is not None and facade and audit.select(key, face)
        uv = None
        if face in textures:
            name, target, mode, _ = textures[face]
            slot, x, y, w, h = placements[name]
            uv = ring_uvs(target, loops, rings)
        if record:
            audit.face(key, face, file, textures.get(face), placements, full, uv is not None)
        if uv is not None:
            if uv.min() < 0 or uv.max() > 1:
                vertices = np.column_stack((pts, uv, np.broadcast_to(normal, pts.shape)))
                color = borders.get(face, materials.get(face, 0))
                for triangle in indices.reshape(-1, 3):
                    for fragment, covered in texture_fragments(vertices[triangle], mode):
                        dest = group_slot(slot if covered else first, group)
                        if covered:
                            if record:
                                audit.photo(dest, len(batches[dest-first])//8, fragment[:,:3], fragment[:,3:5])
                            fragment[:, 3] = x + fragment[:, 3] * w
                            fragment[:, 4] = y + (1-fragment[:, 4]) * h
                            if facade:
                                textured_buildings.add(key)
                        else:
                            if record:
                                audit.uncovered(fragment[:,:3])
                            fragment[:, 3:5] = ((color % side + .5)/side, (color // side + .5)/side)
                        batches[dest-first].frombytes(fragment.astype("<f4").tobytes())
                continue
            slot = group_slot(slot, group)
            if record:
                audit.photo(slot, len(batches[slot-first])//8, pts[indices], uv[indices])
            uv[:, 0] = x + uv[:, 0] * w
            uv[:, 1] = y + (1 - uv[:, 1]) * h
            if facade:
                textured_buildings.add(key)
        else:
            slot = group_slot(first, group)
            color = materials.get(face, 0)
            uv = np.tile(((color % side + .5) / side, (color // side + .5) / side), (len(pts), 1))
        vertices = np.column_stack((pts, uv, np.broadcast_to(normal, pts.shape)))
        batches[slot-first].frombytes(vertices[indices].astype("<f4").tobytes())
    return [np.frombuffer(batch, dtype="<f4").reshape(-1, 8) for batch in batches], textured_buildings
