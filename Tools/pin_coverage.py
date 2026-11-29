"""Measure the survey layers that a 500 m playable pin will use, before generation."""

import json
import os
import tempfile
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from lxml import etree
from PIL import Image, ImageChops, ImageDraw

from build_geometry import paint, pix
from coverage_wall import permits_wall_images, textured_wall
from district_generator import CLIP, survey_features
from district_sources import Location, distinct_building_files, survey_files
import survey_buildings as buildings
import survey_pavement
import survey_terrain


SIZE = 256


def paint_footprints(draw, shapes, value):
    for shape in shapes:
        if shape.interiors:
            # Paint holes into the feature mask without erasing another building.
            mask = Image.new("1", (SIZE, SIZE))
            paint(ImageDraw.Draw(mask), shape, SIZE, 1, 0)
            draw.bitmap((0, 0), mask, fill=value)
        else:
            paint(draw, shape, SIZE, value)


def group_matching_footprints(records):
    # GML IDs are local to a file. Equal IDs from different files must also
    # overlap in area; buildings on opposite sides of a common edge are distinct.
    groups = []
    for record in records:
        group = [record]
        for index in range(len(groups) - 1, -1, -1):
            if any(a.intersection(b).area > 0 for a in record[1]
                   for _, shapes, _ in groups[index] for b in shapes):
                group.extend(groups.pop(index))
        groups.append(group)
    return groups


def building_layers(location, sources):
    features = defaultdict(list)
    for source in distinct_building_files(sources):
        footprints = defaultdict(list)
        for shape, _, key in survey_features(source, location, "bldg", CLIP):
            footprints[key].append(shape)
        if not footprints:
            continue
        root = etree.parse(str(source.local()), etree.XMLParser(huge_tree=True))
        images = {}
        for texture in root.iterfind(".//{*}ParameterizedTexture"):
            if not (texture.findtext("{*}imageURI") or "").strip():
                continue
            mode = texture.findtext("{*}wrapMode", "none").strip()
            for target in texture.iterfind("{*}target"):
                images[target.get("uri", "").lstrip("#")] = (target, mode)
        for feature in root.iterfind(".//{*}Building"):
            key = feature.get(buildings.GID)
            if key not in footprints:
                continue
            lod, faces, _ = buildings.building_geometry(feature)
            photo = permits_wall_images(feature, lod) and any(
                face.get(buildings.GID) in images and textured_wall(face, *images[face.get(buildings.GID)])
                for face in faces)
            if photo or lod >= 2:
                features[key].append((lod, footprints[key], photo))
        del images, root
    roofs, facades, textured = (Image.new("L", (SIZE, SIZE)) for _ in range(3))
    roof_draw, facade_draw, photo_draw = map(ImageDraw.Draw, (roofs, facades, textured))
    lod2_count = lod3_count = photographed = 0
    for records in features.values():
        for group in group_matching_footprints(records):
            highest = max(lod for lod, _, _ in group)
            lod2_count += highest == 2
            lod3_count += highest >= 3
            photographed += any(photo for _, _, photo in group)
            for lod, shapes, photo in group:
                if lod == highest == 2:
                    paint_footprints(roof_draw, shapes, 85)
                elif lod == highest and lod >= 3:
                    paint_footprints(facade_draw, shapes, 170)
                if photo:
                    paint_footprints(photo_draw, shapes, 255)
    # Red stores two independent masks. At 500 m multiple buildings can share a pixel.
    return ImageChops.add(roofs, facades), textured, lod2_count, lod3_count, photographed


def street_layers(location, sources):
    faces, _ = survey_pavement.read(distinct_building_files(sources["tran"]), location)
    road = Image.new("L", (SIZE, SIZE))
    draw = ImageDraw.Draw(road)
    for triangle in faces:
        draw.polygon([pix(x, y, SIZE) for x, y, _ in triangle], fill=255)
    elevation, _ = survey_terrain.sample(location, sources["dem"])
    tin = np.isfinite(elevation)
    ground = Image.fromarray(tin.astype("uint8") * 255).resize((SIZE, SIZE), Image.Resampling.NEAREST)
    return road, ground, len(faces), int(tin.sum())


def write_coverage(lat, lon, output):
    location = Location(lat, lon)
    output = Path(output)
    output.parent.mkdir(exist_ok=True, parents=True)
    with ThreadPoolExecutor(max_workers=2) as pool:
        # The game also queries a wider building radius to catch large buildings straddling mesh boundaries.
        roofs = pool.submit(lambda: building_layers(location, survey_files(location, 520, ("bldg",))["bldg"]))
        road, ground, triangles, cells = street_layers(location, survey_files(location, 250, ("tran", "dem")))
        shape, wall, lod2, lod3, photos = roofs.result()
    info = dict(latitude=lat, longitude=lon, lod2_buildings=lod2, lod3_buildings=lod3,
                detailBuildings=lod2 + lod3, texturedBuildings=photos,
                roadTriangles=triangles, terrainCells=cells)
    # PNG is the completion marker. Readers only consume a result after a successful worker exit.
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        tmp = Path(tmp)
        (tmp / "pin.json").write_text(json.dumps(info), encoding="utf-8")
        Image.merge("RGBA", (shape, wall, road, ground)).save(tmp / "pin.png")
        os.replace(tmp / "pin.json", output.with_suffix(".json"))
        os.replace(tmp / "pin.png", output)
