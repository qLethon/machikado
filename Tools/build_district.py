# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "shapely>=2", "pillow", "lxml", "requests", "mapbox-earcut", "mapbox-vector-tile>=2,<3", "moderngl"]
# ///
"""Build and cache districts. A cache hit only needs the Python standard library."""

import argparse
from contextlib import redirect_stdout
import hashlib
import json
import os
import shutil
import struct
import sys
import tempfile
import time
from pathlib import Path

from district_cache import revision


TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
MAP_FILES = ("district.mesh", "district.nav", "water.mesh", "chart.png", "minimap-lod.png", "selector.png", "heights.png")


def complete(folder):
    try:
        manifest = json.loads((folder / "district.json").read_bytes())
        files = manifest["files"]
        surfaces = ["street", *(f"Facades/Kannai_{i}" for i in range(manifest["facade_batches"]))]
        expected = [*MAP_FILES, *(stem + (".png" if stem + ".png" in files else ".jpg") for stem in surfaces)]
        if "pavement_detail" in manifest:
            expected.append("pavement.png")
        with (folder / "water.mesh").open("rb") as water:
            magic, vertices = struct.unpack("<4sI", water.read(8))
        if magic != b"MWW1" or vertices % 3 or files["water.mesh"] != 8 + 12 * vertices:
            return False
        return all(files[name] > 0 and (folder / name).stat().st_size == files[name] for name in expected)
    except (KeyError, ValueError, TypeError, OSError, struct.error):
        return False


def build_pin(args, progress=None, workload=None):
    if not (-85 <= args.lat <= 85 and -180 <= args.lon <= 180):
        raise ValueError("Coordinates must be finite, latitude within [-85, 85], longitude within [-180, 180].")
    # Exact float representations keep distinct pins separate.
    folder = args.output_root / f"{args.lat}_{args.lon}" / ("auto-" + revision())
    if complete(folder):
        if progress:
            progress("cached")
        return folder
    # Keep a playable district during a temporary point-service outage, then retry on a later visit.
    partial = folder.with_name(folder.name + "-partial")
    if complete(partial) and time.time() - partial.stat().st_mtime < 900:
        if progress:
            progress("cached")
        return partial
    if progress:
        progress("sources")
    from district_sources import Location
    location = Location(args.lat, args.lon)
    from build_interface import render
    from district_generator import generate
    folder.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".building-", dir=folder.parent) as tmp:
        stage = Path(tmp) / "district"
        stage.mkdir()
        with redirect_stdout(sys.stderr):
            stats = generate(location, stage, progress=progress, workload=workload)
        if not stats["street_points_available"]:
            folder = partial
        if progress:
            progress("save")
        render(stage, args.lat, args.lon, stats=stats)
        files = {p.relative_to(stage).as_posix(): p.stat().st_size for p in stage.rglob("*") if p.is_file()}
        manifest = dict(latitude=args.lat, longitude=args.lon, side_m=500, detail="auto",
                        revision=folder.name, files=files, **stats)
        (stage / "district.json").write_text(json.dumps(manifest, indent=2), encoding="utf8")
        if not complete(stage):
            raise ValueError("Generated map has missing assets.")
        try:
            stage.rename(folder)
        except OSError:
            if not folder.is_dir():
                raise
            if not complete(folder):
                # Repair this version in place. The manifest is published last.
                for name in (*files, "district.json"):
                    target = folder / name
                    target.parent.mkdir(exist_ok=True, parents=True)
                    os.replace(stage / name, target)
            elif folder == partial:
                os.utime(partial)
    return folder


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lat", type=float)
    parser.add_argument("--lon", type=float)
    parser.add_argument("--detail", choices=("auto", "fast", "survey"), help=argparse.SUPPRESS)
    parser.add_argument("--output-root", type=Path, default=ROOT / "Saved" / "Districts")
    parser.add_argument("--prepare", action="store_true", help="Pre-generate the same playable pin in its cache.")
    parser.add_argument("--prepare-common", action="store_true", help="Rebake shared materials, tree cards and audio.")
    args = parser.parse_args()
    if (args.lat is None) != (args.lon is None):
        parser.error("--lat and --lon must be supplied together")
    if args.prepare_common and (args.lat is not None or args.prepare):
        parser.error("--prepare-common runs independently of a pin")
    if args.prepare and args.lat is None:
        parser.error("--prepare requires coordinates")
    start = time.perf_counter()
    if args.prepare_common:
        from district_generator import COMMON, prepare_common
        with tempfile.TemporaryDirectory(dir=COMMON.parent) as tmp:
            stage = Path(tmp)
            prepare_common(stage)
            for asset in stage.iterdir():
                os.replace(asset, COMMON / asset.name)
    elif args.lat is None:
        from district_generator import COMMON
        from district_sources import CACHE, KANNAI
        args.lat, args.lon = KANNAI
        pin = build_pin(args)
        # Only deployment differs. The packaged example uses the exact files produced for this pin.
        dest = CACHE / "facade-atlases"
        dest.mkdir(parents=True, exist_ok=True)
        facades = sorted((pin / "Facades").glob("*"))
        checksums = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in facades}
        with tempfile.TemporaryDirectory(dir=dest) as tmp:
            for image in facades:
                staged = Path(tmp) / image.name
                shutil.copyfile(image, staged)
                os.replace(staged, dest / image.name)
        with tempfile.TemporaryDirectory(dir=COMMON.parent) as tmp:
            stage = Path(tmp)
            (stage / "facades.json").write_text(json.dumps(checksums), encoding="utf8")
            for name in (*MAP_FILES, "street.png", "pavement.png", "district.json"):
                shutil.copyfile(pin / name, stage / name)
            for asset in stage.iterdir():
                os.replace(asset, COMMON / asset.name)
    else:
        folder = build_pin(args)
        if folder and not args.prepare:
            path = folder.resolve()
            print(path.relative_to(Path.cwd()) if path.is_relative_to(Path.cwd()) else path)
    print(f"{time.perf_counter() - start:.2f} s", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError) as exc:
        sys.exit(str(exc))
