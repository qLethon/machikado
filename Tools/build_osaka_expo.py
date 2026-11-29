# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "pillow", "scipy", "requests", "mapbox-earcut", "lxml", "shapely", "ispc-texcomp"]
# ///
"""Bake the Osaka Expo special-license CityGML and orthophoto into a fixed district.

Run uv run Tools/build_osaka_expo.py <folder containing city.zip and ortho.zip>.
Use the CityGML and orthophoto archives from the catalog in CATALOG.
"""
import argparse
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from io import BytesIO
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
from zipfile import ZipFile
import zlib

import ispc_texcomp
import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import distance_transform_edt

from district_sources import Location
from survey_buildings import triangulate


CATALOG = "https://www.geospatial.jp/ckan/dataset/plateau-27999-osaka-shi-2025"
LICENSE = "https://gic-plateau.s3.ap-northeast-1.amazonaws.com/2025/expo-doc/3d-license/license.pdf"
SITE = Location(34.6500, 135.3830)
RADIUS = 1000  # One navigation cell spans two metres.
OUT = Path(__file__).resolve().parents[1] / "Content/District/OsakaExpo"
POLYGON = re.compile(rb'<gml:Polygon(?: gml:id="([^"]+)")?>(.*?)</gml:Polygon>', re.S)
LOOP = re.compile(rb'<gml:LinearRing(?: gml:id="([^"]+)")?>\s*<gml:posList>([^<]+)')
UV = re.compile(rb'<app:textureCoordinates ring="#([^"]+)">([^<]+)')
HREF = re.compile(rb'xlink:href="#([^"]+)"')
LOD3 = re.compile(rb'<(bldg:lod3\w+|frn:lod3Geometry)>(.*?)</\1>', re.S)


def local(coords):
    result = coords[..., [1, 0, 2]].copy()
    result[..., 0] = (result[..., 0] - SITE.lon) * SITE.lon_scale
    result[..., 1] = (result[..., 1] - SITE.lat) * 110950
    return result


def target_appearance(data):
    textures, colors = {}, {}
    for blob in re.finditer(rb'<app:ParameterizedTexture\b[^>]*>(.*?)</app:ParameterizedTexture>', data, re.S):
        part = blob[1]
        name = re.search(rb'<app:imageURI>([^<]+)', part)[1].decode()
        for target in re.finditer(rb'<app:target uri="#([^"]+)">(.*?)</app:target>', part, re.S):
            textures[target[1]] = (name, dict(UV.findall(target[2])))
    for blob in re.finditer(rb'<app:X3DMaterial\b[^>]*>(.*?)</app:X3DMaterial>', data, re.S):
        color = tuple(round(float(c)*255) for c in re.search(rb'<app:diffuseColor>([^<]+)', blob[1])[1].split())
        for target in re.findall(rb'<app:target>#([^<]+)', blob[1]):
            colors[target] = color
    return textures, colors


def convert_tile(path, scratch):
    tile = scratch / path.stem
    tile.mkdir(exist_ok=True)
    data = path.read_bytes()
    digest = hashlib.sha256(data)
    digest.update(Path(__file__).read_bytes())
    digest.update(Path(triangulate.__code__.co_filename).read_bytes())
    key = digest.hexdigest()
    inventory = tile/"batches.json"
    if inventory.exists():
        record = json.loads(inventory.read_text())
        if record["key"]==key:
            return [(tile/f"{i}.bin", path.parent/name if name else tile/"materials.png")
                    for i,name in enumerate(record["textures"])]
    textures, colors = target_appearance(data)
    palette = sorted({(141, 143, 141), *colors.values()})
    swatches = Image.new("RGB", (16*len(palette), 16))
    for i, rgb in enumerate(palette):
        swatches.paste(rgb, (16*i, 0, 16*i+16, 16))
    swatches.save(tile/"materials.png")
    paint = {rgb: f"{(i+.5)/len(palette)} .5 ".encode() for i, rgb in enumerate(palette)}
    handles, queue = {}, defaultdict(list)
    def emit(name, vertices):
        if name not in handles:
            handles[name] = (tile/f"{len(handles)}.bin").open("wb")
        handles[name].write(vertices.astype("<f4", copy=False).tobytes())

    def flush(name):
        faces = queue.pop(name)
        pts = local(np.fromstring(b" ".join(p for p, _ in faces), sep=" ").reshape(-1, 4, 3)[:, :3])
        uv = np.fromstring(b" ".join(t for _, t in faces), sep=" ").reshape(-1, 4, 2)[:, :3]
        uv[:, :, 1] = 1-uv[:, :, 1]
        norm = np.cross(pts[:, 1]-pts[:, 0], pts[:, 2]-pts[:, 0])
        lengths = np.linalg.norm(norm, axis=1)
        norm /= np.maximum(lengths[:, None], 1e-30)
        emit(name, np.concatenate((pts, uv, np.broadcast_to(norm[:, None], pts.shape)), axis=2)[lengths>1e-9])

    processed, referenced = set(), set()
    def surface(fid, body):
        if fid and fid in processed:
            return
        processed.add(fid)
        loops = LOOP.findall(body)
        if not loops:
            raise ValueError(f"Missing coordinates for {fid!r}")
        name, coords = textures.get(fid, ("", {}))
        if not name or not all(key in coords for key, _ in loops):
            name = ""
        tint = paint[colors.get(fid, (141, 143, 141))]
        xyz = loops[0][1]
        if len(loops)==1 and len(xyz.split())==12:
            uv = coords[loops[0][0]] if name else tint*4
            queue[name].append((xyz, uv))
            if len(queue[name])>=4096:
                flush(name)
            return
        rings = [local(np.fromstring(x, sep=" ").reshape(-1, 3)[:-1]) for _, x in loops]
        tri = triangulate(rings)
        if tri is None:
            return
        pts, indices, normal = tri
        if name:
            uv = np.concatenate([np.fromstring(coords[key], sep=" ").reshape(-1, 2)[:-1] for key, _ in loops])
            if len(uv)!=len(pts):
                raise ValueError(f"Inconsistent UVs for {fid!r}")
        else:
            uv = np.tile(np.fromstring(tint, sep=" "), (len(pts), 1))
        uv[:, 1] = 1-uv[:, 1]
        emit(name, np.column_stack((pts, uv, np.broadcast_to(normal, pts.shape)))[indices])

    for prop in LOD3.finditer(data):
        referenced.update(HREF.findall(prop[2]))
        for face in POLYGON.finditer(prop[2]):
            surface(face[1], face[2])
    missing = referenced-processed
    if missing:
        for face in POLYGON.finditer(data):
            if face[1] in missing:
                surface(face[1], face[2])
    for name in list(queue):
        flush(name)
    batches = []
    for name, stream in handles.items():
        stream.close()
        texture = path.parent/name if name else tile/"materials.png"
        batches.append((Path(stream.name), texture))
    inventory.write_text(json.dumps({"key":key,"textures":list(handles)}))
    print(path.stem, len(processed), "LOD3 surfaces,", len(batches), "materials", flush=True)
    return batches


def orthophoto(archive):
    # Each source texel is ~0.37 m east and ~0.44 m north. Sample at 0.35 m or finer.
    size = 5760
    photo = Image.new("RGB", (size, size), (50, 72, 80))
    west, south, east, north = SITE.bounds(RADIUS)
    with ZipFile(archive) as z:
        for n in sorted(x for x in z.namelist() if x.lower().endswith(".tfw")):
            sx, _, _, sy, cx, cy = map(float, z.read(n).split())
            with Image.open(BytesIO(z.read(n[:-3]+"tif"))) as im:
                left, top = cx-sx/2, cy-sy/2
                a, e = (east-west)/size/sx, (south-north)/size/sy
                box = (max(0, round((left-west)/sx/a)), max(0, round((top-north)/sy/e)),
                       min(size, round((left+im.width*sx-west)/sx/a)), min(size, round((top+im.height*sy-north)/sy/e)))
                if box[2]<=box[0] or box[3]<=box[1]:
                    continue
                tile = im.convert("RGB").transform((box[2]-box[0], box[3]-box[1]), Image.Transform.AFFINE,
                    (a, 0, (west-left)/sx+box[0]*a, 0, e, (north-top)/sy+box[1]*e), Image.Resampling.BICUBIC)
                photo.paste(tile, box[:2])
    return photo


def terrain(root, ortho, dest):
    parts = []
    for path in sorted((root/"dem").glob("*.gml")):
        coords = re.findall(rb'<gml:posList>([^<]+)', path.read_bytes())
        parts.append(local(np.fromstring(b" ".join(coords), sep=" ").reshape(-1, 4, 3)[:, :3]))
    tris = np.concatenate(parts)
    lower, upper = tris.min(axis=1), tris.max(axis=1)
    tris = tris[((upper[:, :2]>=-RADIUS)&(lower[:, :2]<=RADIUS)).all(axis=1)]
    normal = np.cross(tris[:, 1]-tris[:, 0], tris[:, 2]-tris[:, 0])
    flip = normal[:, 2]<0
    tris[flip] = tris[flip][:, [0, 2, 1]]
    normal[flip] *= -1
    normal /= np.maximum(np.linalg.norm(normal, axis=1)[:, None], 1e-20)
    # The sea/background plane fills gaps outside the survey. Keep all measured terrain triangles.
    axis = np.array([[-1,-1],[1,-1],[1,1],[-1,1]])*RADIUS
    base = np.column_stack((axis, np.full(4, -3.)))[[0,1,2,0,2,3]].reshape(2,3,3)
    geo = np.concatenate((base, tris))
    norms = np.vstack(([[0,0,1]]*2, normal))
    uv = geo[:, :, :2] * [1/(2*RADIUS), -1/(2*RADIUS)] + .5
    vertices = np.concatenate((geo, uv, np.broadcast_to(norms[:,None], geo.shape)), axis=2).astype("<f4")
    grid = np.arange(1-RADIUS, RADIUS, 2)
    xy = np.stack(np.meshgrid(grid, -grid), axis=-1)
    # Evaluate the original DEM triangles at cell centres. Missing survey coverage is sea.
    zgrid = np.full((RADIUS,RADIUS), -3, "<f4")
    for tri, n in zip(tris, normal):
        px = (tri[:, :2]*[1,-1]+RADIUS-1)*.5
        x0,y0 = np.maximum(np.ceil(px.min(axis=0)), 0).astype(int)
        x1,y1 = np.minimum(np.floor(px.max(axis=0))+1, RADIUS).astype(int)
        if x0>=x1 or y0>=y1 or n[2]<1e-8:
            continue
        pts = xy[y0:y1,x0:x1]
        edges = np.roll(tri, -1, axis=0)-tri
        inside = np.ones(pts.shape[:2], bool)
        for p, edge in zip(tri, edges):
            inside &= (pts[:,:,0]-p[0])*edge[1]-(pts[:,:,1]-p[1])*edge[0]<=1e-7
        height = tri[0,2]-(pts-tri[0,:2])@n[:2]/n[2]
        target = zgrid[y0:y1,x0:x1]
        target[inside] = height[inside]
    nav = np.where(zgrid>2, 2, 0).astype("u1")
    # Exclude the supplied building footprints from ground-level bot and player spawns.
    mask = Image.new("L", (RADIUS,RADIUS))
    for path in sorted((root/"bldg").glob("*.gml")):
        for prop in re.finditer(rb'<bldg:lod0RoofEdge>(.*?)</bldg:lod0RoofEdge>', path.read_bytes(), re.S):
            for p in POLYGON.finditer(prop[1]):
                for i, (_, coordinates) in enumerate(LOOP.findall(p[2])):
                    xy_ring = SITE.ring(coordinates)*[.5,-.5]+RADIUS*.5
                    ImageDraw.Draw(mask).polygon(list(map(tuple, xy_ring)), fill=0 if i else 255)
    open_ground = np.asarray(mask)==0
    # Keep automatic departures and bot routes near the venue buildings.
    nav[~open_ground | (distance_transform_edt(open_ground, sampling=2)>100)] = 0
    (dest/"district.nav").write_bytes(struct.pack("<4sI",b"MWN3",RADIUS)+nav.tobytes()+zgrid.tobytes())
    photo = orthophoto(ortho)
    photo.save(dest/"street.png", compress_level=4)
    chart = np.array(photo.resize((RADIUS,RADIUS), Image.Resampling.LANCZOS))
    # The chart reserves an exact RGB swatch for water and missing DEM coverage.
    water = zgrid<=2
    chart[np.all(chart==[139,182,191], axis=2)] = [138,182,191]
    chart[water] = [139,182,191]
    sheet = Image.fromarray(chart)
    sheet.save(dest/"chart.png")
    selector = Image.new("RGB", (1280,720), "#17232c")
    selector.paste(sheet.resize((584,584),Image.Resampling.LANCZOS),(574,72))
    selector.save(dest/"selector.png")
    (dest/"water.mesh").write_bytes(struct.pack("<4sI",b"MWW1",0))
    return vertices.tobytes()


def gpu_texture(job):
    source, dest, cache = job
    digest = hashlib.sha256(b"BC7-fast-v1"+source.read_bytes()).hexdigest()
    cached = cache/(digest+".bc7")
    if cached.exists():
        shutil.copyfile(cached,dest)
        return
    with Image.open(source) as im:
        rgba = im.convert("RGBA")
        w,h = rgba.size
        if w%4 or h%4:
            w,h = (w+3)//4*4,(h+3)//4*4
            rgba = rgba.resize((w,h),Image.Resampling.BICUBIC)
        blocks = ispc_texcomp.compress_blocks_bc7(ispc_texcomp.RGBASurface(rgba.tobytes(), w, h),
                                                  ispc_texcomp.BC7EncSettings.from_profile("fast"))
    dest.write_bytes(struct.pack("<4sII",b"MBC7",w,h)+zlib.compress(blocks, 5))
    # A source sheet can serve multiple mesh sections. Publish cached blocks atomically.
    temporary = cached.with_suffix(f".{os.getpid()}.tmp")
    shutil.copyfile(dest,temporary)
    temporary.replace(cached)


def share_textures(folder, count):
    indices, first = [], {}
    for i in range(count):
        path = folder/f"Kannai_{i}.bc7"
        digest = hashlib.sha256(path.read_bytes()).digest()
        canonical = first.setdefault(digest, i)
        indices.append(canonical)
        if i!=canonical:
            path.unlink()
    return indices


def bake(cache, dest):
    dest.mkdir(parents=True, exist_ok=True)
    facades = dest/"Facades"
    facades.mkdir(exist_ok=True)
    with ZipFile(cache/"city.zip") as z:
        for member in z.infolist():
            if not member.filename.startswith("udx/") or not member.filename.endswith((".jpg", ".gml")):
                continue
            path = (cache/member.filename).resolve()
            if not path.is_relative_to(cache):
                raise ValueError(member.filename)
            if not path.is_file() or path.stat().st_size!=member.file_size:
                path.parent.mkdir(exist_ok=True, parents=True)
                with z.open(member) as source, path.open("wb") as target:
                    shutil.copyfileobj(source,target)
    udx = cache/"udx"
    scratch = cache/"converted"
    scratch.mkdir(exist_ok=True)
    paths = sorted([*(udx/"bldg").glob("*.gml"), *(udx/"frn").glob("*.gml")])
    with ProcessPoolExecutor(4) as pool:
        jobs = [pool.submit(convert_tile, path, scratch) for path in paths]
        ground = terrain(udx, cache/"ortho.zip",dest)
        sheets = [batch for job in jobs for batch in job.result()]
    # Split the largest sections at triangle boundaries to keep the native district loader limits.
    batches = [ground]+[b""]*8
    textures = []
    blocks = scratch/"blocks"
    blocks.mkdir(exist_ok=True)
    for path, image in sheets:
        with path.open("rb") as stream:
            while block := stream.read(999999*32):
                textures.append((image, facades/f"Kannai_{len(textures)}.bc7", blocks))
                batches.append(block)
    with ProcessPoolExecutor(8) as pool:
        list(pool.map(gpu_texture, textures))
    raw = b"MW04"+struct.pack("<I",len(batches))+b"".join(struct.pack("<I",len(b)//32)+b for b in batches)
    (dest/"district.mesh").write_bytes(struct.pack("<4sI",b"MWZ4",len(raw))+zlib.compress(raw,6))
    manifest = dict(name="大阪・関西万博", latitude=SITE.lat,longitude=SITE.lon, size_m=2*RADIUS,
                    buildings=sum(p.read_bytes().count(b"<bldg:Building ") for p in paths if p.parent.name=="bldg"),
                    furniture=sum(p.read_bytes().count(b"<frn:CityFurniture ") for p in paths if p.parent.name=="frn"),
                    triangles=sum(len(b)//96 for b in batches), texture_sections=len(textures),
                    survey_texture_indices=share_textures(facades,len(textures)),
                    attribution="国土交通省 Project PLATEAU・2025年日本国際博覧会 3D都市モデル（2025年度）を加工して作成",
                    source=CATALOG, terms=LICENSE, use="非営利利用に限る")
    (dest/"district.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2)+"\n", encoding="utf8")
    print(manifest, flush=True)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archives", type=Path)
    parser.add_argument("--output", type=Path, default=OUT)
    args = parser.parse_args()
    bake(args.archives.resolve(), args.output)
