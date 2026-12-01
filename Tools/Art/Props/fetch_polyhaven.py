"""Fetch the map-builder's Poly Haven presets and keep their provenance.

Downloads go to Tools/Art/Props/Vendor/<id>/ (not tracked by Git). The ledger
sources.json is tracked: it records each asset's page, authors, licence,
retrieval date, chosen format and the MD5 of every file, so a later fetch can
be checked against the exact originals the presets were built from.

Poly Haven assets are CC0 1.0 (https://polyhaven.com/license). Their live API is
used with a dedicated User-Agent and one request at a time, as its terms ask
(https://github.com/Poly-Haven/Public-API/blob/master/ToS.md). The website
itself is never scraped.

    py -3 Tools/Art/Props/fetch_polyhaven.py            # fetch missing files, update the ledger
    py -3 Tools/Art/Props/fetch_polyhaven.py --offline  # only verify local files against the ledger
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
AGENT = "Mapwar-prop-fetch/1.0 (map builder presets)"
RESOLUTION = "2k"

# The chosen assets are listed in polyhaven.txt, one ID per line. They were
# picked for a bright toy-scale room: clean shapes and colours that read at a
# distance; rusted, broken, weapon-like and very heavy (>150k triangle) pieces
# were passed over. Furniture categories become climbable terrain, the rest cover.
TERRAIN_CATEGORIES = {"furniture", "seating", "table", "shelves", "bed"}


def chosen():
    lines = (HERE / "polyhaven.txt").read_text(encoding="utf-8").splitlines()
    return [line.split("#")[0].strip() for line in lines if line.split("#")[0].strip()]


def get_json(path):
    request = urllib.request.Request(f"{API}/{path}", headers={"User-Agent": AGENT})
    with urllib.request.urlopen(request, timeout=60) as response:
        return json.load(response)


def md5(path):
    digest = hashlib.md5()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def download(url, target, expected):
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_suffix(target.suffix + ".part")
    request = urllib.request.Request(url, headers={"User-Agent": AGENT})
    with urllib.request.urlopen(request, timeout=300) as response, partial.open("wb") as f:
        while block := response.read(1 << 20):
            f.write(block)
    if md5(partial) != expected:
        partial.unlink()
        raise ValueError(f"MD5 mismatch for {url}")
    partial.replace(target)


def safe_relative(name):
    path = Path(name)
    if path.is_absolute() or ".." in path.parts:
        raise ValueError(f"Unsafe file path from API: {name}")
    return path


def fetch(asset_id, ledger):
    info = get_json(f"info/{asset_id}")
    role = "terrain" if TERRAIN_CATEGORIES & set(info.get("categories", [])) else "cover"
    files = get_json(f"files/{asset_id}")
    entry = files["gltf"][RESOLUTION]["gltf"]
    wanted = {Path(entry["url"].rsplit("/", 1)[1]): entry}
    for relative, item in entry.get("include", {}).items():
        wanted[safe_relative(relative)] = item
    record = ledger.get(asset_id, {})
    for relative, item in wanted.items():
        target = VENDOR / asset_id / relative
        if not (target.exists() and md5(target) == item["md5"]):
            download(item["url"], target, item["md5"])
    ledger[asset_id] = {
        "name": info["name"],
        "role": ledger.get(asset_id, {}).get("role", role),
        "page": f"https://polyhaven.com/a/{asset_id}",
        "authors": sorted(info.get("authors", {})),
        "license": "CC0 1.0",
        "license_url": "https://polyhaven.com/license",
        "retrieved": record.get("retrieved") if record.get("files") == {
            str(p.as_posix()): i["md5"] for p, i in wanted.items()} else datetime.date.today().isoformat(),
        "format": f"glTF {RESOLUTION}",
        "polycount": info.get("polycount"),
        "dimensions_mm": info.get("dimensions"),
        "modifications": "none yet; converted for the map builder by Tools/Art/Props",
        "files": {str(p.as_posix()): i["md5"] for p, i in wanted.items()},
    }
    size = sum(i["size"] for i in wanted.values())
    print(f"{asset_id:28s} {len(wanted):3d} files {size / 1e6:6.1f} MB")


def verify(ledger):
    bad = 0
    for asset_id, record in sorted(ledger.items()):
        for relative, expected in record["files"].items():
            target = VENDOR / asset_id / relative
            if not target.exists() or md5(target) != expected:
                print(f"missing or changed: {asset_id}/{relative}")
                bad += 1
    print(f"{len(ledger)} assets checked, {bad} problems")
    return bad == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--offline", action="store_true", help="verify local files only")
    args = parser.parse_args()
    ledger = json.loads(LEDGER.read_text(encoding="utf-8")) if LEDGER.exists() else {}
    if args.offline:
        sys.exit(0 if verify(ledger) else 1)
    failed = []
    for asset_id in chosen():
        if asset_id in ledger and all((VENDOR / asset_id / f).exists() for f in ledger[asset_id]["files"]):
            continue
        try:
            fetch(asset_id, ledger)
        except Exception as error:  # Keep the rest; report every failure at the end.
            failed.append((asset_id, error))
            print(f"{asset_id:28s} FAILED {error}")
        LEDGER.write_text(json.dumps(dict(sorted(ledger.items())), ensure_ascii=False, indent=2) + "\n",
                          encoding="utf-8")
    if failed:
        sys.exit(f"{len(failed)} assets failed: {', '.join(a for a, _ in failed)}")


if __name__ == "__main__":
    main()
