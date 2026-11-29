# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "shapely>=2", "pillow", "lxml", "requests", "mapbox-earcut", "mapbox-vector-tile>=2,<3", "moderngl"]
# ///
"""Compare a generated pin's actual mesh and atlas pixels with its PLATEAU wall faces."""

import argparse
import csv
import json
import struct
import sys
from functools import lru_cache
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image, ImageChops

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


@lru_cache(maxsize=None)
def sheet_name(folder, slot):
    return next(folder.glob(f"Kannai_{slot}.*")).name


@lru_cache(maxsize=None)
def check_image(original, atlas, x, y, w, h):
    with Image.open(original) as src, Image.open(atlas) as sheet:
        size = np.array(sheet.size)
        origin = np.rint(size*[x,y]).astype(int)
        extent = np.rint(size*[w,h]).astype(int)
        match = np.array_equal(extent, src.size)
        if match:
            crop = sheet.crop((*origin, *(origin+extent)))
            match = ImageChops.difference(crop.convert("RGB"), src.convert("RGB")).getbbox() is None
        return src.size, size, origin, bool(match)


def density(points, texels):
    edges = points[1:]-points[0]
    normal = np.cross(*edges)
    area = np.linalg.norm(normal)/2
    if area < 1e-9:
        return 0., None
    normal /= 2*area
    horizontal = np.cross([0,0,1],normal)
    length = np.linalg.norm(horizontal)
    if length < 1e-6:
        return area, None
    horizontal /= length
    axes = np.array([horizontal, np.cross(normal,horizontal)])
    gradients = np.linalg.solve(edges @ axes.T, texels[1:]-texels[0])
    return area, np.linalg.norm(gradients,axis=1)


class FacadeAudit:
    def __init__(self, folder, building, face, material_count):
        self.folder, self.building, self.filter_face = folder, building, face
        self.material_count = material_count
        self.rows, self.batches = [], []
        self.mesh = np.memmap(folder/"district.mesh", dtype="u1", mode="r")
        magic, count = struct.unpack_from("<4sI",self.mesh)
        if magic != b"MW04":
            raise ValueError("Expected a textured district.mesh")
        offset = 8
        for _ in range(count):
            n, = struct.unpack_from("<I",self.mesh,offset)
            self.batches.append(np.frombuffer(self.mesh,"<f4",n*8,offset+4).reshape(-1,8))
            offset += 4+n*32
        if offset != len(self.mesh):
            raise ValueError("Invalid mesh length")

    def select(self, key, face):
        return (not self.building or key==self.building) and (not self.filter_face or face==self.filter_face)

    def face(self, key, face, file, texture, placements, full, valid):
        row = dict(building=key, face=face, photo="", status="no_photo", photo_m2=0., outside_m2=0., density_m2=0.,
                   source_h_px_m=0., source_v_px_m=0., mesh_h_px_m=0., mesh_v_px_m=0.,
                   mesh_error_px=0., previous_gpu_error_px=0., split_gpu_error_px=0.)
        self.row = row
        self.rows.append(row)
        if texture is None:
            return
        name = texture[0]
        slot,x,y,w,h = placements[name]
        generated = self.folder/"Facades"/sheet_name(full,slot)
        self.size,self.sheet,self.origin,match = check_image(file.folder/name, generated,x,y,w,h)
        row.update(photo=name, status="ok" if match else "atlas_pixels_changed")
        if not valid:
            row["status"] = "invalid_source_rings"

    def uncovered(self, verts):
        self.row["outside_m2"] += np.linalg.norm(np.cross(verts[1]-verts[0],verts[2]-verts[0]))/2

    def photo(self, slot, start, xyz, uv):
        verts = self.batches[self.material_count+slot][start:start+len(xyz)].astype(float)
        # Building placement can add a constant elevation. Relative heights and XY must agree.
        if (len(verts)!=len(xyz) or not np.allclose(verts[:,:2],xyz[:,:2],rtol=0,atol=.0002)
                or np.ptp(verts[:,2]-xyz[:,2]) > .0002):
            raise ValueError(f"Mesh no longer matches source geometry at {self.row['face']}")
        expected = uv.copy()
        expected[:,1] = 1-expected[:,1]
        expected = expected*self.size+self.origin
        packed = verts[:,3:5]
        whole = np.floor(packed*1024)
        split = (whole + (packed*1024-whole).astype("f2").astype(float))/1024
        row = self.row
        for key, coord in (("mesh_error_px",packed), ("previous_gpu_error_px",packed.astype("f2").astype(float)),
                           ("split_gpu_error_px",split)):
            row[key] = max(row[key],float(abs(coord*self.sheet-expected).max()))
        measured = packed*self.sheet
        for p, src, dst, geo in zip(xyz.reshape(-1,3,3), expected.reshape(-1,3,2), measured.reshape(-1,3,2),
                                    verts[:,:3].reshape(-1,3,3)):
            area, original = density(p,src)
            _, actual = density(geo,dst)
            row["photo_m2"] += area
            if original is None or actual is None:
                continue
            row["density_m2"] += area
            for key,value in zip(("source_h_px_m","source_v_px_m","mesh_h_px_m","mesh_v_px_m"),[*original,*actual]):
                row[key] += area*value

    def write(self, path):
        if not self.rows:
            raise ValueError("No matching wall faces in this pin")
        for row in self.rows:
            area = row["photo_m2"]
            if row["density_m2"]:
                for k in ("source_h_px_m","source_v_px_m","mesh_h_px_m","mesh_v_px_m"):
                    row[k] /= row["density_m2"]
            if row["status"] == "ok":
                if row["mesh_error_px"] > .02:
                    row["status"] = "conversion_drift"
                elif row["outside_m2"] > 0:
                    row["status"] = "partly_outside_photo" if area else "outside_photo"
            for key,value in row.items():
                if isinstance(value,float):
                    row[key] = round(value,6)
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w",encoding="utf-8-sig",newline="") as f:
            writer = csv.DictWriter(f,fieldnames=self.rows[0].keys())
            writer.writeheader()
            writer.writerows(self.rows)
        return not any(r["status"] in ("conversion_drift","atlas_pixels_changed") for r in self.rows)


def main():
    from shapely.geometry import box
    from district_generator import CLIP, MATERIALS, clip_features, survey_features
    from district_sources import Location, SurveyFile
    from survey_buildings import build
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("district", type=Path, help="Generated pin directory containing district.mesh and Facades/")
    parser.add_argument("--building")
    parser.add_argument("--face")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    manifest = json.loads((args.district/"district.json").read_bytes())
    loc = Location(manifest["latitude"],manifest["longitude"])
    audit = FacadeAudit(args.district,args.building,args.face,len(MATERIALS))
    indoor_groups = ({"indoor_batches": [], "indoor_door_batches": []}
                     if "indoor_batches" in manifest or "indoor_door_batches" in manifest else None)
    first = 0
    with TemporaryDirectory() as tmp:
        for url in manifest["building_sources"]:
            source = SurveyFile(url)
            group = clip_features(survey_features(source,loc,"bldg",box(-520,-520,520,520)),CLIP)
            batches, _, _, _ = build(source,group,lambda x,y:0.,loc,Path(tmp),first,[],audit=audit,
                                     indoor_groups=indoor_groups)
            first += len(batches)
    ok = audit.write(args.output)
    print(f"{len(audit.rows)} faces: {args.output}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
