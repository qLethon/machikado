# /// script
# requires-python = ">=3.11"
# dependencies = ["lxml", "numpy", "shapely>=2", "scipy", "pillow", "mapbox-earcut", "requests"]
# ///
"""Index actual detailed buildings, textured facades and LOD3 roadway surfaces for the pin map."""

import argparse
import gzip
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import time
import zipfile
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

import numpy as np
import shapely
from lxml import etree

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from coverage_wall import coordinates, permits_wall_images, textured_wall
from district_sources import public_building_url
from survey_buildings import GID, building_geometry

API = "https://api.plateauview.mlit.go.jp/datacatalog"
DEFAULT_OUTPUT = Path(__file__).resolve().parents[2] / "Content/District/plateau-detail-coverage.bin"
LAT_CELLS, LON_CELLS = 3840, 2560
HREF = "{http://www.w3.org/1999/xlink}href"


def request(url, headers=None):
    for attempt in range(4):
        try:
            return urlopen(Request(url, headers=headers or {}), timeout=90)
        except HTTPError as error:
            if (error.code != 429 and error.code < 500) or attempt == 3:
                raise
        except (URLError, TimeoutError):
            if attempt == 3:
                raise
        time.sleep(2**attempt)


def fetch_json(url, allow_missing=False):
    try:
        with request(url) as response:
            return json.load(response)
    except HTTPError as error:
        if allow_missing and error.code == 404:
            return {"cities": []}
        raise


class ZipDirectory:
    """Seekable HTTP range reader. zipfile only needs the tail and central directory."""

    def __init__(self, url):
        self.url = url
        with request(url, {"Range": "bytes=-65557", "Accept-Encoding": "identity"}) as response:
            if response.status != 206:
                raise ValueError(f"Archive has no range support: {url}")
            self.size = int(response.headers["Content-Range"].split("/")[-1])
            self.tail = response.read()
        self.pos = 0

    def seekable(self):
        return True

    def tell(self):
        return self.pos

    def seek(self, pos, whence=0):
        self.pos = (0, self.pos, self.size)[whence] + pos
        return self.pos

    def read(self, size=-1):
        end = min(self.pos + size, self.size) if size >= 0 else self.size
        start, self.pos = self.pos, end
        if end <= start:
            return b""
        if start >= self.size - len(self.tail):
            offset = start - (self.size - len(self.tail))
            return self.tail[offset:offset + end-start]
        with request(self.url, {"Range": f"bytes={start}-{end-1}", "Accept-Encoding": "identity"}) as response:
            if response.status != 206:
                raise ValueError(f"Archive range read failed: {self.url}")
            return response.read()


def image_meshes(dataset):
    # Coarse LOD1 solids can still carry a real facade image. Inspect the
    # original archive's image inventory instead of discarding all such files.
    meshes = set()
    with zipfile.ZipFile(ZipDirectory(dataset["url"])) as archive:
        for name in archive.namelist():
            name = "/" + name.lower().lstrip("/")
            if "/udx/bldg/" not in name or not name.endswith(
                    (".jpg", ".jpeg", ".png", ".tif", ".tiff", ".webp", ".bmp", ".gif", ".dds", ".jp2")):
                continue
            match = re.search(r"/udx/bldg/(\d{6,11})_bldg[^/]*/", name)
            if not match:
                # An image shared across mesh directories can be referenced by any building file.
                return dataset["url"], None
            meshes.add(match[1])
    return dataset["url"], meshes


def footprint(poly):
    rings = []
    for loop in poly.findall("{*}exterior/{*}LinearRing") + poly.findall("{*}interior/{*}LinearRing"):
        points = coordinates(loop)
        if len(points) < 3:
            return None
        rings.append(np.column_stack(((points[:, 1] - 100) * LON_CELLS, points[:, 0] * LAT_CELLS)))
    if not rings:
        return None
    geom = shapely.Polygon(rings[0], rings[1:])
    if not geom.is_valid:
        geom = geom.buffer(0)
    return geom if geom.area > 0 else None


def building_footprints(building, surfaces, ground):
    outlines = (building.findall("{*}lod0RoofEdge/.//{*}Polygon")
                or building.findall("{*}lod0FootPrint/.//{*}Polygon")
                or building.findall(".//{*}BuildingPart/{*}lod0RoofEdge/.//{*}Polygon")
                or building.findall(".//{*}BuildingPart/{*}lod0FootPrint/.//{*}Polygon") or ground)
    # Older files sometimes only describe a solid. Its XY coverage is the
    # union of its exterior faces, preserving its courtyards and separate parts.
    for poly in outlines or surfaces:
        shape = footprint(poly)
        if shape is not None:
            yield shape


def building_shapes(root, levels, superseded=frozenset()):
    textures = {}
    for tex in root.iterfind(".//{*}ParameterizedTexture"):
        if tex.findtext("{*}imageURI", "").strip():
            mode = tex.findtext("{*}wrapMode", "none").strip()
            for target in tex.iterfind("{*}target"):
                textures[target.get("uri", "").removeprefix("#")] = (target, mode)
    for building in root.iterfind(".//{*}Building"):
        lod, surfaces, ground = building_geometry(building)
        if not lod:
            continue
        photo = permits_wall_images(building, lod) and any(
            face.get(GID) in textures and textured_wall(face, *textures[face.get(GID)]) for face in surfaces)
        # Each building contributes only its best exterior. Different buildings
        # can still set both geometry bits in the same map cell.
        key = building.get(GID)
        geometry = 8 if lod >= 3 else 1 if lod == 2 else 0
        if geometry and key:
            levels[geometry].add(key)
            if geometry == 1 and key in superseded:
                geometry = 0
        flags = geometry | (2 if photo else 0)
        if not flags:
            continue
        for shape in building_footprints(building, surfaces, ground):
            yield shape, flags


def road_shapes(root):
    polys = {p.get(GID): p for p in root.iterfind(".//{*}Polygon") if p.get(GID)}
    seen = set()
    for road in root.iterfind(".//{*}Road"):
        for area in [road, *road.iterfind(".//{*}TrafficArea"), *road.iterfind(".//{*}AuxiliaryTrafficArea")]:
            surface = area.find("{*}lod3MultiSurface")
            if surface is None:
                continue
            faces = surface.findall(".//{*}Polygon")
            for ref in surface.iterfind(".//{*}surfaceMember"):
                href = ref.get(HREF, "").removeprefix("#")
                if href in polys:
                    faces.append(polys[href])
            for face in faces:
                identifier = face.get(GID) or face
                if identifier not in seen:
                    seen.add(identifier)
                    shape = footprint(face)
                    if shape is not None:
                        yield shape, 4


def grid(shapes):
    # Query actual polygon intersections, including holes. A small isolated
    # building must still mark its cell when no cell center falls inside it.
    if not shapes:
        return np.empty((0, 3), "<i4")
    polygons = [g for g, _ in shapes]
    kinds = np.array([k for _, k in shapes], np.uint8)
    west, south, east, north = shapely.total_bounds(polygons)
    tree = shapely.STRtree(polygons)
    rows = []
    for r0 in range(int(np.floor(south)), int(np.ceil(north)), 64):
        for c0 in range(int(np.floor(west)), int(np.ceil(east)), 64):
            y, x = np.mgrid[r0:min(r0+64, int(np.ceil(north))), c0:min(c0+64, int(np.ceil(east)))]
            x, y = x.ravel(), y.ravel()
            cell, feature = tree.query(shapely.box(x, y, x+1, y+1), predicate="intersects")
            masks = np.zeros(len(x), np.uint8)
            np.bitwise_or.at(masks, cell, kinds[feature])
            keep = masks != 0
            if keep.any():
                rows.append(np.column_stack((y[keep], x[keep], masks[keep])))
    return np.concatenate(rows).astype("<i4") if rows else np.empty((0, 3), "<i4")


def local_file(url, compressed):
    key = hashlib.sha256(url.encode()).hexdigest()[:24]
    shared = Path(os.environ.get("MAPWAR_SOURCE_CACHE", Path(tempfile.gettempdir()) / "mapwar-geo"))
    local = shared / "citygml" / key / url.rsplit("/", 1)[1]
    if local.is_file():
        return local.open("rb")
    path = compressed / (key + ".gz")
    if not path.is_file():
        for retry in range(4):
            try:
                try:
                    response = request(url, {"Accept-Encoding": "gzip"})
                except HTTPError as error:
                    alternate = public_building_url(url)
                    if error.code != 404 or not alternate:
                        raise
                    response = request(alternate, {"Accept-Encoding": "gzip"})
                with response:
                    with tempfile.NamedTemporaryFile(dir=compressed, delete=False) as output:
                        part = Path(output.name)
                        try:
                            if response.headers.get("Content-Encoding") == "gzip":
                                shutil.copyfileobj(response, output, 1024*512)
                            else:
                                with gzip.GzipFile(fileobj=output, mode="wb", compresslevel=1) as gz:
                                    shutil.copyfileobj(response, gz, 1024*512)
                            output.close()
                            os.replace(part, path)
                        finally:
                            output.close()
                            part.unlink(missing_ok=True)
                break
            except HTTPError:
                raise
            except OSError:
                if retry == 3:
                    raise
                time.sleep(2**retry)
    return gzip.open(path, "rb")


def extract(job, superseded=frozenset()):
    kind, url, compressed, cache = job
    key = hashlib.sha256(url.encode()).hexdigest()[:24]
    if superseded:
        key += '-' + hashlib.sha256('\n'.join(sorted(superseded)).encode()).hexdigest()[:16]
    output = cache / (key + ".cells")
    if not output.is_file():
        try:
            with local_file(url, compressed) as source:
                root = etree.parse(source, etree.XMLParser(huge_tree=True))
        except HTTPError as error:
            # Abort before replacing the shipped map; a missing file is unknown coverage.
            raise RuntimeError(f"HTTP {error.code} loading {url}") from None
        levels = {1: set(), 8: set()}
        shapes = list(building_shapes(root, levels, superseded) if kind == "bldg" else road_shapes(root))
        del root
        cells = grid(shapes)
        # Publish the building IDs before the cells so an interrupted first pass
        # can safely resume. Roads have no building identities to reconcile.
        if kind == 'bldg' and not superseded:
            with tempfile.NamedTemporaryFile(dir=cache, delete=False, mode='w', encoding='utf-8') as file:
                part = Path(file.name)
                json.dump([sorted(levels[1]), sorted(levels[8])], file, separators=(',', ':'))
            os.replace(part, output.with_suffix('.levels'))
        with tempfile.NamedTemporaryFile(dir=cache, delete=False) as file:
            part = Path(file.name)
            cells.tofile(file)
        os.replace(part, output)
    return output


def candidate_footprints(job, keys):
    _, url, compressed, _ = job
    with local_file(url, compressed) as source:
        root = etree.parse(source, etree.XMLParser(huge_tree=True))
    result = {}
    for building in root.iterfind('.//{*}Building'):
        key = building.get(GID)
        if key in keys:
            lod, surfaces, ground = building_geometry(building)
            result[key] = shapely.union_all(list(building_footprints(building, surfaces, ground)))
    return result


def resolve_building_levels(pool, jobs, paths):
    # Municipalities and split files may publish the same exterior twice. GML
    # IDs are local to a document, so an ID match also needs positive geographic
    # overlap. Re-rasterize affected files to preserve other buildings and photos.
    roof_ids, detailed_sources = {}, {}
    for i, ((kind, *_), path) in enumerate(zip(jobs, paths, strict=True)):
        if kind == 'bldg':
            roofs, facades = json.loads(path.with_suffix('.levels').read_bytes())
            roof_ids[i] = roofs
            for key in facades:
                detailed_sources.setdefault(key, []).append(i)
    candidates = {}
    pairs = []
    for i, roofs in roof_ids.items():
        for key in roofs:
            for j in detailed_sources.get(key, ()):
                candidates.setdefault(i, set()).add(key)
                candidates.setdefault(j, set()).add(key)
                pairs.append((key, i, j))
    futures = {i: pool.submit(candidate_footprints, jobs[i], keys) for i, keys in candidates.items()}
    footprints = {i: future.result() for i, future in futures.items()}
    superseded = {}
    for key, i, j in pairs:
        if footprints[i][key].intersection(footprints[j][key]).area > 0:
            superseded.setdefault(i, set()).add(key)
    futures = {i: pool.submit(extract, jobs[i], keys) for i, keys in superseded.items()}
    for i, future in futures.items():
        paths[i] = future.result()
    print(f"{len(detailed_sources):,} distinct LOD3+ IDs; reconciled {sum(map(len, superseded.values()))} "
          f"lower LOD copies in {len(superseded)} files", flush=True)


def source_urls():
    catalog = fetch_json(f"{API}/plateau-datasets")
    codes = sorted({c["city_code"] for c in catalog["citygml"]})
    archives = [d for d in catalog["citygml"] if "bldg" in d["feature_types"]]
    with ThreadPoolExecutor(6) as pool:
        inventory = dict(pool.map(image_meshes, archives))
    result = {}
    for i in range(0, len(codes), 8):
        ids = ",".join(codes[i:i+8])
        cities = fetch_json(f"{API}/citygml/{ids}?types=bldg,tran", allow_missing=True)["cities"]
        for city in sorted(cities, key=lambda c: c["year"]):
            for kind, min_lod in (("bldg", 2), ("tran", 3)):
                updated = {}
                for item in city["files"].get(kind, []):
                    urls = updated.setdefault(item["code"], [])
                    photo_meshes = inventory.get(city["url"])
                    might_have_images = kind == "bldg" and (photo_meshes is None or item["code"] in photo_meshes)
                    lod = item.get("maxLod")
                    if item.get("features") != 0 and (lod is None or lod >= min_lod or might_have_images):
                        urls.append(item["url"])
                for code, urls in updated.items():
                    result[city["cityCode"], kind, code] = urls
    return sorted({(kind, url) for (_, kind, _), urls in result.items() for url in urls})


def write_index(paths, output):
    data = np.concatenate([np.fromfile(p, "<i4").reshape(-1, 3) for p in paths])
    data = data[np.lexsort((data[:, 1], data[:, 0]))]
    first = np.r_[0, np.flatnonzero((np.diff(data[:, :2], axis=0) != 0).any(axis=1)) + 1]
    flags = np.bitwise_or.reduceat(data[:, 2], first)
    y, x = data[first, :2].T
    start = np.r_[0, np.flatnonzero((np.diff(y) != 0) | (np.diff(x) != 1) | (np.diff(flags) != 0)) + 1]
    end = np.r_[start[1:] - 1, len(flags) - 1]
    runs = np.column_stack((y[start], x[start], x[end] + 1, flags[start])).astype("<i4")
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as file:
        part = Path(file.name)
        file.write(struct.pack("<4sIII", b"MPC3", LAT_CELLS, LON_CELLS, len(runs)))
        runs.tofile(file)
    os.replace(part, output)
    print(f"{len(paths)} source files, {len(flags):,} occupied cells, {len(runs):,} runs -> {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--cache", type=Path, default=Path(tempfile.gettempdir()) / "mapwar-coverage-source")
    parser.add_argument("--workers", type=int, default=6)
    args = parser.parse_args()
    compressed = args.cache / "gz"
    revision = hashlib.sha256()
    for source in (Path(__file__), Path(__file__).parents[1]/"survey_buildings.py",
                   Path(__file__).parents[1]/"coverage_wall.py"):
        revision.update(source.read_bytes())
    cache = args.cache / ("cells-" + revision.hexdigest()[:12])
    for folder in (compressed, cache, args.output.parent):
        folder.mkdir(parents=True, exist_ok=True)
    jobs = [(kind, url, compressed, cache) for kind, url in source_urls()]
    print(f"Inspecting {len(jobs)} files...", flush=True)
    with ProcessPoolExecutor(args.workers) as pool:
        paths = []
        for n, path in enumerate(pool.map(extract, jobs), 1):
            paths.append(path)
            if n % 100 == 0:
                print(f"{n}/{len(jobs)}", flush=True)
        resolve_building_levels(pool, jobs, paths)
    write_index(paths, args.output)


if __name__ == "__main__":
    main()
