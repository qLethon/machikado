"""Generate a playable 500 m district around a geographic coordinate."""

import hashlib
import math
import os
import struct
import wave
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
from collections import Counter

import mapbox_earcut
import numpy as np
from lxml import etree
from PIL import Image, ImageDraw, ImageFilter, ImageFont
from scipy import ndimage
from shapely.geometry import Polygon, box
from shapely import STRtree, union_all
from build_geometry import pieces, pix, paint, terrain_mesh
from district_sources import CACHE, distinct_building_files, fetch, survey_files
import district_tiles
import district_water
import river_surface
import survey_buildings
import survey_pavement
import survey_trees
import survey_terrain
import street_points

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT / "Content" / "District"
GRID = 250
CHART_SIZE = 1000
CLIP = box(-250, -250, 250, 250)
MATERIALS = [
    "street",
    "roof",
    "limestone",
    "glass",
    "brick",
    "shop",
    "metal",
    "leaves",
    "bark",
]


def survey_features(source, location, kind, clip):
    tag, lod = ("Building", "lod0RoofEdge") if kind == "bldg" else ("Road", "lod1MultiSurface")
    xmin, ymin, xmax, ymax = clip.bounds
    path = source.local()
    for _, node in etree.iterparse(
        str(path), events=("end",), tag="{*}" + tag, huge_tree=True
    ):
        height = float(node.findtext("{*}measuredHeight") or 12)
        ident = node.get("{http://www.opengis.net/gml}id", "")
        surfaces = node.findall("{*}" + lod + "/.//{*}Polygon")
        if kind == "bldg" and not surfaces:
            surfaces = node.findall("{*}lod0FootPrint/.//{*}Polygon")
        if kind == "bldg" and not surfaces:
            surfaces = (node.findall(".//{*}BuildingPart/{*}lod0RoofEdge/.//{*}Polygon") or
                        node.findall(".//{*}BuildingPart/{*}lod0FootPrint/.//{*}Polygon"))
        if kind == "bldg" and not surfaces:
            surfaces = node.findall(".//{*}GroundSurface/.//{*}Polygon")
        if kind == "bldg" and not surfaces:
            # LOD1-only models may provide just a solid. Its lowest horizontal face is the footprint.
            candidates = []
            for poly in node.findall(".//{*}lod1Solid/.//{*}Polygon"):
                points = poly.findtext("{*}exterior/.//{*}posList")
                if points:
                    xyz = np.fromstring(points, sep=" ").reshape(-1, 3)
                    if np.ptp(xyz[:, 2]) < .2:
                        candidates.append((xyz[:, 2].mean(), poly))
            if candidates:
                bottom = min(z for z, _ in candidates)
                surfaces = [poly for z, poly in candidates if z < bottom + .2]
        # A standalone LOD4 model can provide the measured roof or room floors
        # without any LOD0 footprint or LOD1 solid. Project its real polygons.
        project_footprint = kind == "bldg" and not surfaces
        if project_footprint:
            surfaces = (node.findall(".//{*}RoofSurface/{*}lod4MultiSurface/.//{*}Polygon") or
                        node.findall(".//{*}FloorSurface/{*}lod4MultiSurface/.//{*}Polygon"))
            projected = []
        for polygon in surfaces:
            pos = polygon.find("{*}exterior/.//{*}posList")
            if pos is None:
                continue
            exterior = location.ring(pos.text)
            if np.any(exterior.max(axis=0) < (xmin, ymin)) or np.any(
                exterior.min(axis=0) > (xmax, ymax)
            ):
                continue
            holes = [location.ring(p.text) for p in polygon.findall("{*}interior/.//{*}posList")]
            shape = Polygon(exterior, holes)
            if not shape.is_valid:
                shape = shape.buffer(0)
            clipped = shape.intersection(clip)
            if project_footprint:
                projected.extend(pieces(clipped))
            else:
                for p in pieces(clipped):
                    yield p, max(3.0, min(130.0, height)), ident
        if project_footprint and projected:
            for p in pieces(union_all(projected)):
                yield p, max(3.0, min(130.0, height)), ident
        node.clear()
        while node.getprevious() is not None:
            del node.getparent()[0]


def facade(out, rng, name, wall, frame, pane):
    size = 512
    img = Image.new("RGB", (size, size), wall)
    d = ImageDraw.Draw(img)
    gloss = Image.new("L", (size, size), 205)
    gd = ImageDraw.Draw(gloss)
    if name == "brick":
        for y in range(0, size, 12):
            d.line((0, y, 512, y), fill=(101, 85, 75), width=2)
            for x in range(-28 + (y // 12 % 2) * 24, size, 48):
                d.line((x, y, x, y + 12), fill=(100, 83, 72), width=2)
    else:
        for y in range(0, 512, 32):
            d.line((0, y, 512, y), fill=tuple(max(v - 12, 0) for v in wall))
    for row in range(2):
        for col in range(3):
            x, y = col * 171 + 12, row * 256 + 25
            w, h = (150, 208) if name == "glass" else (133, 161)
            if name == "shop":
                x, y, w, h = col * 171 + 2, row * 256 + 35, 165, 211
            d.rectangle((x - 4, y - 4, x + w + 5, y + h + 7), fill=frame)
            warm = (col + row * 2) % 4 == 0 and name != "glass"
            top, bottom = (
                ((167, 151, 117), (82, 80, 69))
                if warm
                else (pane, tuple(max(0, v - 40) for v in pane))
            )
            for k in range(h):
                t = k / h
                c = tuple(int(a * (1 - t) + b * t) for a, b in zip(top, bottom))
                d.line((x, y + k, x + w, y + k), fill=c)
            for xx in (x + w // 2, x + w):
                d.line((xx, y, xx, y + h), fill=frame, width=4)
            d.line(
                (x, y + int(0.28 * h), x + w, y + int(0.28 * h)), fill=frame, width=4
            )
            d.line(
                (x - 3, y + h + 5, x + w + 4, y + h + 5),
                fill=tuple(min(255, v + 26) for v in wall),
                width=4,
            )
            gd.rectangle((x, y, x + w, y + h), fill=54)
            gd.line((x + w // 2, y, x + w // 2, y + h), fill=153, width=4)
            gd.line((x, y + int(0.28 * h), x + w, y + int(0.28 * h)), fill=153, width=4)
    if name == "shop":
        img = Image.new("RGB", (1024, 512), (115, 108, 94))
        d = ImageDraw.Draw(img)
        gloss = Image.new("L", img.size, 207)
        gd = ImageDraw.Draw(gloss)
        lettering = ImageFont.truetype(
            str(Path(os.environ["WINDIR"]) / "Fonts" / "yumin.ttf"), 39
        )
        small = ImageFont.truetype(
            str(Path(os.environ["WINDIR"]) / "Fonts" / "bahnschrift.ttf"), 17
        )
        for j, (sign, english, board) in enumerate(
            [
                ("喫 茶", "COFFEE", (64, 76, 67)),
                ("日々書房", "BOOKS", (107, 67, 49)),
                ("青 果", "MARKET", (64, 82, 89)),
            ]
        ):
            l = j * 341
            d.rectangle((l + 6, 24, l + 335, 104), fill=board)
            d.text(
                (l + 171, 59), sign, font=lettering, anchor="mm", fill=(224, 217, 187)
            )
            d.text(
                (l + 171, 88), english, font=small, anchor="mm", fill=(199, 189, 162)
            )
            d.rectangle(
                (l + 9, 111, l + 332, 139), fill=tuple(min(255, v + 32) for v in board)
            )
            for k in range(4):
                x = l + 15 + 78 * k
                d.rectangle((x, 145, x + 72, 452), fill=(51, 57, 54))
                for y in range(147, 445):
                    t = (y - 147) / 300
                    c = (int(128 - 64 * t), int(150 - 84 * t), int(151 - 93 * t))
                    d.line((x + 3, y, x + 68, y), fill=c)
                gd.rectangle((x + 3, 147, x + 68, 444), fill=62)
                d.line((x, 221, x + 72, 221), fill=(75, 81, 76), width=5)
                if k == 0:
                    d.rectangle((x + 57, 299, x + 61, 336), fill=(164, 164, 144))
                else:
                    for y in [365, 399, 435]:
                        d.line((x + 6, y, x + 64, y), fill=(106, 98, 75), width=4)
                        for b in range(5):
                            d.rectangle(
                                (x + 8 + b * 10, y - 13, x + 14 + b * 10, y - 3),
                                fill=(111 + 12 * (b % 2), 102, 81),
                            )
            d.line((l, 466, l + 341, 466), fill=(170, 159, 137), width=4)
    gloss.save(out / (name + "-rough.png"))
    pixels = np.array(img).astype(float) + rng.normal(0, 2, (img.height, img.width, 1))
    Image.fromarray(np.uint8(np.clip(pixels, 0, 255))).save(
        out / (name + ".jpg"), quality=91
    )


def road_detail(out):
    noise = np.random.default_rng(706)
    fine = noise.normal(0, 1, (512, 512))
    aggregate = ndimage.gaussian_filter(noise.normal(0, 1, fine.shape), 1.3, mode="wrap")
    height = .46 * fine + 2.1 * aggregate
    brightness = np.clip(228 + 17 * height, 165, 255).astype(np.uint8)
    Image.fromarray(brightness).convert("RGB").save(out / "asphalt-grain.jpg", quality=93)
    dx = (np.roll(height, 1, axis=1) - np.roll(height, -1, axis=1)) * .33
    dy = (np.roll(height, 1, axis=0) - np.roll(height, -1, axis=0)) * .33
    normals = np.dstack([dx, dy, np.ones_like(dx)])
    normals /= np.linalg.norm(normals, axis=2, keepdims=True)
    Image.fromarray(((normals * .5 + .5) * 255).astype(np.uint8)).save(out / "asphalt-normal.png")


def clip_features(features, clip):
    return [(piece, height, key) for geom, height, key in features if geom.intersects(clip)
            for piece in pieces(geom.intersection(clip))]


def minimap_building_mask(footprints, triangles, size):
    # A land footprint can miss elevated corridors and entire wings. Rasterize
    # the same triangles as the game, including their actual openings.
    mask = Image.new("L", (size, size))
    draw = ImageDraw.Draw(mask)
    if triangles:
        xy = np.concatenate(triangles)
        xy = np.stack(pix(xy[:,:,0], xy[:,:,1], size), axis=-1)
        for vertices in xy.astype(np.int32).reshape(-1, 6).tolist():
            draw.polygon(vertices, fill=255)
    else:
        for shape in pieces(union_all(footprints)):
            if shape.interiors:
                single = Image.new("1", mask.size)
                paint(ImageDraw.Draw(single), shape, size, 1, 0)
                draw.bitmap((0, 0), single, fill=255)
            else:
                paint(draw, shape, size, 255)
    bounds = mask.getbbox()
    if bounds:
        # Leave two clear pixels for the inner outline's erosion kernel.
        x0, y0, x1, y1 = bounds
        bounds = max(0, x0-2), max(0, y0-2), min(size, x1+2), min(size, y1+2)
        return bounds, mask.crop(bounds)


def minimap_lod_overlay(masks, size):
    overlay = Image.new("RGBA", (size, size))
    for lod, fill, edge in ((3, "#3978BA", "#245584"), (4, "#B34083", "#7E2959")):
        for bounds, mask in masks[lod]:
            overlay.paste(edge, bounds, mask)
            overlay.paste(fill, bounds, mask.filter(ImageFilter.MinFilter(5)))
    return overlay


def generate(location, out, progress=None, workload=None):
    def report(phase, done=0, total=0):
        if progress:
            progress(phase, done, total)

    skyline = box(-520, -520, 520, 520)
    rng = np.random.default_rng(429)
    sources = survey_files(location, 250, ("bldg", "tran", "frn", "veg", "dem", "wtr"))
    data = district_tiles.features(location)
    water, water_sources = district_water.water_features(location, sources.get("wtr", []), data, CLIP)
    woodland = clip_features(data["landcover"], CLIP)
    building_files = distinct_building_files(survey_files(location, 520, ("bldg",))["bldg"])
    def footprints(source):
        return list(survey_features(source, location, "bldg", skyline))
    building_files = list(building_files)
    with ThreadPoolExecutor(max_workers=3) as pool:
        all_surveyed = dict(zip(building_files, pool.map(footprints, building_files)))
    buildings_by_file = {source: clip_features(group, CLIP) for source, group in all_surveyed.items()}
    surveyed = [item for group in all_surveyed.values() for item in group]
    outlines = [item[0] for item in surveyed]
    index = STRtree(outlines)
    def replaced(outline):
        return any(outline.intersection(outlines[i]).area > .15 * min(outline.area, outlines[i].area)
                   for i in index.query(outline, predicate="intersects"))
    all_buildings = surveyed + [item for item in data["building"] if not replaced(item[0])]
    buildings = clip_features(all_buildings, CLIP)
    road_files = list(distinct_building_files(sources["tran"]))
    roads = [item for source in road_files for item in survey_features(source, location, "tran", CLIP)]
    pavement_appearance, road_photo_sources = [], []
    road_faces, traffic_areas = survey_pavement.read(road_files, location, pavement_appearance, road_photo_sources)
    # Some tiles only encode classified areas. Include their footprint in navigation too.
    covered_roads = union_all([p for p, _, _ in roads])
    outlines = (Polygon(rings[0], rings[1:]) for _, rings in traffic_areas)
    classified = union_all([p for p in outlines if p.is_valid and p.area]).intersection(CLIP)
    roads.extend((p, 0, "") for p in pieces(classified.difference(covered_roads)))
    covered_roads = covered_roads.union(classified)
    # A road's display width along a quay can overlap the water. Keep the surveyed
    # footprint and admit additional road geometry over water only at mapped crossings.
    wet_extent = union_all([p for p,_,_ in water])
    open_channel = wet_extent.difference(river_surface.crossings(wet_extent,data)) if water else wet_extent
    for p, h, key in clip_features(data["transportation"], CLIP):
        missing = p.difference(covered_roads)
        if open_channel.intersects(missing):
            missing = missing.difference(open_channel)
        roads.extend((part, h, key) for part in pieces(missing))
    if workload:
        workload([source for source, footprints in buildings_by_file.items() if footprints],
                 sources.get("frn", []), sources.get("veg", []))
    report("terrain")
    ground, terrain_sources = survey_terrain.sample(location, sources.get("dem", []))
    covered = np.isfinite(ground)
    elevation_source = "PLATEAU TIN"
    if not covered.all():
        fallback, fallback_name = district_tiles.elevation(location, buildings)
        ground[~covered] = fallback[~covered]
        elevation_source = "PLATEAU TIN + " + fallback_name if covered.any() else fallback_name
    # Use local elevations so the 8-bit shadow map also works in high-altitude cities.
    ground_origin = float(np.floor(ground.min()))
    ground -= ground_origin

    def altitude(x, y):
        gx = min(249, max(0, (x + 249) / 2))
        gy = min(249, max(0, (249 - y) / 2))
        i, j = int(gx), int(gy)
        a, b = gx - i, gy - j
        return (1 - b) * (
            (1 - a) * ground[j, i] + a * ground[j, min(i + 1, 249)]
        ) + b * (
            (1 - a) * ground[min(j + 1, 249), i]
            + a * ground[min(j + 1, 249), min(i + 1, 249)]
        )

    road_faces[:,:,2] -= ground_origin
    street_height = survey_pavement.placement_height(road_faces, altitude)
    geom = [[] for _ in MATERIALS]

    def vertex(x, y, z, u, v, n):
        return (x, y, z, u, v, *n)

    def top(p, z, m):
        rings = [np.array(r.coords)[:-1] for r in [p.exterior, *p.interiors]]
        pts = np.concatenate(rings)
        for i in mapbox_earcut.triangulate_float64(
            pts, np.cumsum([len(r) for r in rings], dtype=np.uint32)
        ):
            x, y = pts[i]
            geom[m].append(vertex(x, y, z, x / 5, y / 5, (0, 0, 1)))

    def walls(p, z, h, m, foot, style):
        for line in [p.exterior, *p.interiors]:
            coords = list(line.coords)
            for (x, y), (xx, yy) in zip(coords, coords[1:]):
                dist = math.hypot(xx - x, yy - y)
                if dist < 0.01:
                    continue
                norm = ((yy - y) / dist, (x - xx) / dist, 0)

                def band(a, b, idx, repeat):
                    u = max(1, round(dist / 8))
                    if idx == 5:
                        u = max(1, round(dist / 12))
                    offset = (style % 3) / 3 if idx == 5 else 0
                    q = [
                        vertex(x, y, a, offset, repeat, norm),
                        vertex(xx, yy, a, u + offset, repeat, norm),
                        vertex(xx, yy, b, u + offset, 0, norm),
                        vertex(x, y, b, offset, 0, norm),
                    ]
                    geom[idx].extend(q[i] for i in [0, 1, 2, 0, 2, 3])

                if foot < z:
                    band(foot, z, 6, 1)
                split = min(z + 3.7, z + h) if m != 6 else z
                if split > z:
                    band(z, split, 5, 1)
                if z + h > split:
                    band(split, z + h, m, max(.5, round((z + h - split) / 6.4 * 2) / 2))

    photos, fixtures, props = [], [], []
    detailed = set()
    photographed = set()
    indoor_groups = {"indoor_batches": [], "indoor_door_batches": []}
    minimap_masks = {3: [], 4: []}
    fixture_counts = Counter()
    signal_points = []
    osm_trees = osm_signals = 0
    surveyed_trees = woodland_trees = 0
    street_points_available = True
    pavement_markings = []
    report("buildings")
    full = out / "Facades"
    samples = []
    for i, (source, footprints) in enumerate(buildings_by_file.items()):
        if footprints:
            # GML IDs are scoped to this source file.
            minimap_buildings = {}
            batches, keys, offsets, textured = survey_buildings.build(source, footprints, altitude, location,
                full, len(photos), geom[6], lambda done, total: report(
                    "buildings", i*total + done, len(buildings_by_file)*total), indoor_groups=indoor_groups,
                minimap_buildings=minimap_buildings)
            fallback = {}
            for shape, _, key in footprints:
                if key in minimap_buildings and not minimap_buildings[key][1]:
                    fallback.setdefault(key, []).append(shape)
            for key, (lod, triangles) in minimap_buildings.items():
                mask = minimap_building_mask(fallback.get(key, ()), triangles, CHART_SIZE)
                if mask:
                    minimap_masks[lod].append(mask)
            minimap_buildings.clear()
            photos.extend(batches)
            detailed.update(keys)
            photographed.update(textured)
            samples.extend(offsets)
        report("buildings", i+1, len(buildings_by_file))
    report("objects")
    furniture = sources.get("frn", [])
    vegetation = sources.get("veg", [])
    object_inputs = len(furniture) + len(vegetation) + 1
    for i, source in enumerate(furniture):
        batches, obstacles, counts, points = survey_buildings.furniture(
            source, [] if terrain_sources else samples, altitude, location, full, len(photos), ground_origin,
            lambda done, total: report("objects", i*total + done, object_inputs*total),
            pavement=lambda feature, code: pavement_markings.extend(survey_pavement.markings(feature, code, location)))
        photos.extend(batches)
        fixtures.extend(obstacles)
        fixture_counts.update(counts)
        signal_points.extend(points)
        report("objects", i+1, object_inputs)
    for i, source in enumerate(vegetation, start=len(furniture)):
        props.extend(survey_trees.plant(source.local(), location.ring, street_height, geom[7]))
        report("objects", i+1, object_inputs)
    surveyed_trees = len(props)
    rows = []
    batches, obstacles, osm_trees, osm_signals, street_points_available = street_points.add_points(
        location, street_height, roads, buildings, water, props, signal_points, geom[7], full, len(photos),
        need_trees=not props,
        need_signals=not (fixture_counts["4900"] or signal_points), rows=rows)
    photos.extend(batches)
    fixtures.extend(obstacles)
    row_trees, planting_trees = street_points.plant_street_trees(
        traffic_areas, rows, [*(p for p, _, _ in [*buildings, *water]), *fixtures],
        props, street_height, geom[7])
    if not surveyed_trees:
        woodland_trees = street_points.plant_woodland(location, woodland, [*roads, *buildings, *water],
                                                     props, altitude, geom[7])
    report("surfaces")
    for p, h, key in all_buildings:
        if key in detailed:
            continue
        # Sample along the actual perimeter, including between corners on long walls.
        # Floors stay level and a foundation reaches the lowest ground on the parcel.
        outline = np.asarray(p.exterior.segmentize(5).coords)[:-1]
        edge_ground = ndimage.map_coordinates(ground, [(249-outline[:,1])/2, (outline[:,0]+249)/2],
                                               order=1, mode="nearest")
        z = max(float(np.median(edge_ground)) - .10, float(edge_ground.max()) - h + .5)
        style = int(hashlib.sha1(key.encode()).hexdigest()[:8], 16)
        material = 6
        walls(p, z, h, material, float(edge_ground.min()) - .3, style // 3)
        top(p, z + h, 1)
    dry, banks, decks, surface = river_surface.build(terrain_mesh(ground), ground, ground_origin, water, roads, road_faces)
    river_surface.write(out / "water.mesh", surface)
    if len(banks):
        geom[2] = np.concatenate((np.asarray(geom[2]).reshape(-1,8), banks)).astype("<f4")
    geom[0] = survey_pavement.pavement_mesh(dry, road_faces, ground)
    if len(decks):
        geom[0] = np.concatenate((geom[0], decks))
    geom[0], road_sheets, photo_triangles = survey_pavement.road_photos(
        geom[0], road_photo_sources, location, full, len(photos), ground_origin)
    photos.extend(road_sheets)
    batches = [*geom, *photos]
    if len(batches) > 512 or any(len(batch) > 1000000 for batch in batches):
        raise ValueError("This district exceeds the game mesh limits. Try a nearby pin.")
    with (out / "district.mesh").open("wb") as f:
        f.write(b"MW04")
        f.write(struct.pack("<I", len(geom) + len(photos)))
        for batch in batches:
            f.write(struct.pack("<I", len(batch)))
            f.write(np.array(batch, dtype="<f4").tobytes())

    n = district_tiles.STREET_PIXELS
    mask = Image.new("L", (n, n))
    md = ImageDraw.Draw(mask)
    for p, _, _ in roads:
        paint(md, p, n, 255, 0)
    road = np.array(mask) > 0
    a = np.tile(np.array([139, 132, 119], dtype=np.int16), (n, n, 1))
    # Draw enclosing shores before islands, including any separate pond on an island.
    waterways = sorted(pieces(union_all([p for p,_,_ in water])), key=lambda p: p.envelope.area, reverse=True)
    if waterways:
        wet = Image.new("L", (n,n))
        wet_draw = ImageDraw.Draw(wet)
        for polygon in waterways:
            paint(wet_draw, polygon, n, 255, 0)
        a[np.asarray(wet) > 0] = [93, 133, 143]
    a[road] = [77, 79, 79]
    a += rng.normal(0, 6, (n, n, 1)).astype(np.int16)
    street = Image.fromarray(np.uint8(np.clip(a, 0, 255)))
    sd = ImageDraw.Draw(street)
    crossings = []
    for p, _, _ in roads:
        rect = np.array(p.minimum_rotated_rectangle.exterior.coords)[:4]
        edges = np.roll(rect, -1, axis=0) - rect
        widths = np.linalg.norm(edges, axis=1)
        length, width = max(widths), min(widths)
        if not (width > 8 and length > 22 and length / width > 2.5):
            continue
        dx, dy = edges[np.argmax(widths)] / length
        cx, cy = p.centroid.coords[0]
        cross_x, cross_y = cx + dx * length * 0.27, cy + dy * length * 0.27
        if width > 8 and all(
            (cross_x - a) ** 2 + (cross_y - b) ** 2 > 34**2 for a, b in crossings
        ):
            clip = p.buffer(-0.35)
            for side in np.arange(-width * 0.48, width * 0.48, 1.1):
                corners = [
                    (
                        cross_x + dx * l - dy * (side + w),
                        cross_y + dy * l + dx * (side + w),
                    )
                    for l, w in [(-1.7, 0), (1.7, 0), (1.7, 0.53), (-1.7, 0.53)]
                ]
                for stripe in pieces(Polygon(corners).intersection(clip)):
                    paint(sd, stripe, n, (201, 202, 187))
            crossings.append((cross_x, cross_y))
        for pos in np.arange(-length * 0.35, length * 0.35, 8):
            x, y = cx + dx * pos, cy + dy * pos
            from shapely.geometry import Point

            if p.contains(Point(x, y)) and p.boundary.distance(Point(x, y)) > 3:
                sd.line(
                    (pix(x, y, n), pix(x + dx * 3, y + dy * 3, n)),
                    fill=(196, 189, 162),
                    width=2,
                )
    ground_texture = "generated pavement"
    imagery = district_tiles.aerial_photo(location, n)
    if imagery is not None:
        photo, cover = imagery
        # A roof in the orthophoto belongs on its building, never on a street.
        mask_draw = ImageDraw.Draw(cover)
        for p, _, _ in buildings:
            for expanded in pieces(p.buffer(1.5)):
                paint(mask_draw, expanded, n, 0)
        cover = cover.filter(ImageFilter.MinFilter(3)).filter(ImageFilter.GaussianBlur(1))
        imagery = photo, cover
        ground_texture = "GSI seamlessphoto"
    street, detail = survey_pavement.apply(street, pavement_appearance, pavement_markings, imagery)
    has_paving = detail.getchannel("G").getbbox() is not None
    (detail if has_paving else Image.new("RGB",(1,1))).save(out / "pavement.png", compress_level=1)
    street.save(out / "street.png", compress_level=1)
    report("navigation")
    block = Image.new("L", (GRID, GRID))
    bd = ImageDraw.Draw(block)
    for p in waterways:
        paint(bd, p, GRID, 255, 0)
    roadsmall = np.asarray(mask.resize((GRID, GRID), Image.Resampling.NEAREST)) > 0
    block.paste(0, mask=Image.fromarray(roadsmall))
    for p, _, _ in buildings:
        for footprint in pieces(p.buffer(0.7)):
            paint(bd, footprint, GRID, 255, 0)
    for obstacle in fixtures:
        paint(bd, obstacle, GRID, 255)
    for x, y in props:
        px, py = pix(x, y, GRID)
        bd.point((int(px), int(py)), fill=255)
    free = np.asarray(block) == 0
    free[[0, -1], :] = False
    free[:, [0, -1]] = False
    groups, num = ndimage.label(free)
    if not num:
        raise ValueError("No walkable ground in this 500 m district.")
    road_groups = np.unique(groups[roadsmall & free])
    sizes = np.bincount(groups.ravel())
    if len(road_groups):
        walk = groups == road_groups[np.argmax(sizes[road_groups])]
        starts = walk & roadsmall
    else:
        walk = groups == (1 + np.argmax(sizes[1:]))
        starts = walk
    flags = walk.astype(np.uint8) + starts.astype(np.uint8)
    (out / "district.nav").write_bytes(
        b"MWN2" + struct.pack("<I", GRID) + flags.tobytes() + ground.tobytes()
    )
    chart = Image.new("RGB", (CHART_SIZE, CHART_SIZE), (211, 212, 199))
    cd = ImageDraw.Draw(chart)
    for p in waterways:
        paint(cd, p, CHART_SIZE, (139, 182, 191), (211, 212, 199))
    chart.paste((248, 244, 226), mask=mask.resize(chart.size,Image.Resampling.NEAREST))
    for p, h, _ in buildings:
        k = min(55, int(h))
        paint(cd, p, CHART_SIZE, (155 - k // 3, 174 - k // 4, 171 - k // 5))
        cd.line(
            [pix(x, y, CHART_SIZE) for x, y in p.exterior.coords],
            fill=(113, 140, 139),
            width=2,
        )
    chart.save(out / "chart.png")
    minimap_lod_overlay(minimap_masks, chart.width).save(out / "minimap-lod.png")
    blockers = Image.new("L", (768, 768))
    sh = ImageDraw.Draw(blockers)
    for p, h, _ in sorted(buildings, key=lambda entry: entry[1]):
        paint(sh, p, 768, min(255, round(h + altitude(p.centroid.x, p.centroid.y))))
    blockers.save(out / "heights.png")
    print(
        f"{len(buildings)} buildings, {len(roads)} road polygons, {walk.sum()} walkable cells, {sum(map(len, [*geom, *photos])) // 3} triangles"
    )
    return {"buildings": len(buildings), "road_polygons": len(roads), "walkable_cells": int(walk.sum()),
            "water_sources": water_sources, "water_area_m2": sum(p.area for p in waterways),
            "water_triangles": len(surface)//3, "water_survey_area_m2": sum(p.area for p,plane,_ in water if plane is not None),
            "water_estimated_level_area_m2": sum(p.area for p,plane,_ in water if plane is None),
            "surveyed_road_triangles": len(road_faces), "road_sources": [source.url for source in road_files],
            "spawn_surface": "road" if len(road_groups) else "ground",
            "ground_origin_m": ground_origin, "elevation_source": elevation_source,
            "ground_relief_m": float(np.ptp(ground)), "terrain_sources": terrain_sources,
            "terrain_survey_cells": int(covered.sum()), "surveyed_trees": surveyed_trees,
            "surveyed_fixtures": sum(fixture_counts.values()) + len(signal_points),
            "surveyed_signals": fixture_counts["4900"] + len(signal_points),
            "osm_trees": osm_trees, "woodland_trees": woodland_trees, "osm_signals": osm_signals,
            "tree_row_trees": row_trees, "planting_area_trees": planting_trees,
            "street_points_available": street_points_available,
            "ground_texture": ground_texture, "facade_batches": len(photos),
            **{name: [len(MATERIALS) + slot for slot in slots] for name, slots in indoor_groups.items() if slots},
            "road_photo_triangles": photo_triangles, "pavement_detail": has_paving,
            "surveyed_buildings": len(detailed), "textured_buildings": len(photographed),
            "building_sources": [source.url for source, footprints in buildings_by_file.items() if footprints]}


def prepare_common(out):
    rng = np.random.default_rng(429)
    road_detail(out)
    roof = Image.fromarray(
        np.uint8(
            np.clip(rng.normal(115, 9, (256, 256, 1)) + np.array([8, 5, 0]), 0, 255)
        )
    )
    rd = ImageDraw.Draw(roof)
    for i in range(0, 256, 64):
        rd.line((i, 0, i, 256), fill=(81, 79, 76), width=2)
    roof.save(out / "roof.jpg", quality=85)
    facade(out, rng, "limestone", (187, 177, 155), (74, 79, 78), (100, 132, 144))
    facade(out, rng, "glass", (102, 117, 121), (54, 64, 68), (125, 161, 178))
    facade(out, rng, "brick", (154, 107, 84), (83, 69, 63), (103, 121, 125))
    facade(out, rng, "shop", (112, 111, 100), (55, 60, 60), (124, 147, 146))
    for mat, base, noise in [
        ("metal", (105, 112, 109), 4),
        ("leaves", (85, 114, 65), 27),
        ("bark", (105, 88, 69), 15),
    ]:
        texture = np.clip(
            np.array(base) + rng.normal(0, noise, (128, 128, 1)), 0, 255
        ).astype(np.uint8)
        Image.fromarray(texture).save(out / (mat + ".jpg"), quality=90)
    for name, duration, start, end in [
        ("pulse", 0.12, 740, 315),
        ("chime", 0.21, 740, 1320),
    ]:
        rate = 44100
        t = np.arange(int(rate * duration)) / rate
        phase = 2 * np.pi * (start * t + 0.5 * (end - start) / duration * t * t)
        envelope = np.minimum(t / 0.008, 1) * np.exp(-t * 5 / duration)
        sound = (np.sin(phase) + 0.22 * np.sin(phase * 2)) * envelope * 0.24
        with wave.open(str(out / (name + ".wav")), "wb") as audio:
            audio.setparams((1, 2, rate, 0, "NONE", ""))
            audio.writeframes((sound * 32767).astype("<i2").tobytes())
    survey_trees.bake_cards(CACHE, out / "tree-cards.png", fetch)
