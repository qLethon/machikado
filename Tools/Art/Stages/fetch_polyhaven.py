"""Fetch the stage presets' Poly Haven textures and window views, with provenance.

Downloads go to Tools/Art/Stages/Vendor/ (not tracked). sources.json (tracked)
records each asset's page, authors, licence, retrieval date and file MD5s.
Assets are CC0 1.0 (https://polyhaven.com/license); the public API is used with
a dedicated User-Agent, one request at a time.

    py -3 Tools/Art/Stages/fetch_polyhaven.py            # fetch missing files
    py -3 Tools/Art/Stages/fetch_polyhaven.py --offline  # verify local files only
"""
import argparse
import datetime
import hashlib
import json
import sys
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
VENDOR = HERE / "Vendor"
LEDGER = HERE / "sources.json"
API = "https://api.polyhaven.com"
AGENT = "Mapwar-stage-fetch/1.0 (map builder stages)"

# Surface textures: 2K colour and ambient occlusion (the district material reads colour only).
TEXTURES = {
    "wood_table_001": "workbench top",
    "plywood": "workbench apron and legs",
    "laminate_floor_02": "room floor",
    "white_plaster_02": "room walls",
    "ceiling_interior": "room ceiling",
    "fabric_pattern_07": "rug under the workbench",
    "leafy_grass": "garden, pool and town lawns",
    "clay_roof_tiles_02": "garden house roof",
    "marble_01": "kitchen counter and vanity tops",
    "square_tiled_wall": "kitchen backsplash",
    "rounded_square_tiled_wall": "bathroom wall tiles",
    "smooth_concrete_floor": "garage floor",
    "painted_metal_shutter": "garage shutter",
    "concrete_tiles": "factory yard floor",
    "red_brick_03": "factory yard walls",
    "corrugated_iron_02": "factory warehouse roofs",
    "patio_tiles": "model town plaza",
}
# Window views: the tone-mapped 8K equirectangular JPG, reprojected per window.
VIEWS = {"suburban_garden": "workbench room window"}


def get(url):
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": AGENT}), timeout=300)


def md5(path):
    digest = hashlib.md5()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def download(url, target, expected=None):
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_suffix(target.suffix + ".part")
    with get(url) as response, partial.open("wb") as f:
        while block := response.read(1 << 20):
            f.write(block)
    if expected and md5(partial) != expected:
        partial.unlink()
        raise ValueError(f"MD5 mismatch for {url}")
    partial.replace(target)


def fetch(asset_id, use, ledger):
    info = json.load(get(f"{API}/info/{asset_id}"))
    files = json.load(get(f"{API}/files/{asset_id}"))
    wanted = {}
    if asset_id in VIEWS:
        item = files["tonemapped"]
        wanted["view.jpg"] = item
    else:
        for key, name in (("Diffuse", "diffuse.jpg"), ("AO", "ao.jpg")):
            if key in files:
                wanted[name] = files[key]["2k"]["jpg"]
        if "diffuse.jpg" not in wanted:  # Fabric sets name their colour variants col_1, col_2 ...
            wanted["diffuse.jpg"] = files["col_1"]["2k"]["jpg"]
    for name, item in wanted.items():
        target = VENDOR / asset_id / name
        if not (target.exists() and item.get("md5") and md5(target) == item["md5"]):
            download(item["url"], target, item.get("md5"))
    ledger[asset_id] = {
        "name": info["name"],
        "use": use,
        "page": f"https://polyhaven.com/a/{asset_id}",
        "authors": sorted(info.get("authors", {})),
        "license": "CC0 1.0",
        "license_url": "https://polyhaven.com/license",
        "retrieved": datetime.date.today().isoformat(),
        "real_size_mm": info.get("dimensions"),
        "files": {name: {"url": item["url"], "md5": md5(VENDOR / asset_id / name)} for name, item in wanted.items()},
    }
    size = sum(item["size"] for item in wanted.values())
    print(f"{asset_id:22s} {len(wanted)} files {size / 1e6:5.1f} MB  {use}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--offline", action="store_true")
    args = parser.parse_args()
    ledger = json.loads(LEDGER.read_text(encoding="utf-8")) if LEDGER.exists() else {}
    if args.offline:
        bad = [f"{a}/{n}" for a, r in ledger.items() for n, f in r["files"].items()
               if not (VENDOR / a / n).exists() or md5(VENDOR / a / n) != f["md5"]]
        print(f"{len(ledger)} assets checked, {len(bad)} problems {bad}")
        sys.exit(1 if bad else 0)
    for asset_id, use in {**TEXTURES, **VIEWS}.items():
        fetch(asset_id, use, ledger)
        LEDGER.write_text(json.dumps(dict(sorted(ledger.items())), ensure_ascii=False, indent=2) + "\n",
                          encoding="utf-8")


if __name__ == "__main__":
    main()
