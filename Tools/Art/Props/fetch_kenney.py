"""Register Kenney CC0 building kits for diorama maps and record their provenance.

Kenney refuses scripted downloads, so each kit is downloaded by hand from its
page ("Download" -> "Continue without donating...") and the ZIP is saved in
Tools/Art/Props/Vendor/kenney/ (not tracked by Git), either under Kenney's own
name kenney_<kit>_<version>.zip or as <kit>.zip. Toy Car Kit and Food Kit can also
be downloaded from Kenney's OpenGameArt releases. This script
extracts the archive beside it, verifies its CC0 statement and records
the page, licence, registration date, archive size and MD5, and the licence
file shipped in the archive, in sources-kenney.json (tracked).

    py -3 Tools/Art/Props/fetch_kenney.py            # register ZIPs that are present
    py -3 Tools/Art/Props/fetch_kenney.py --offline  # verify archives against the ledger
"""
import argparse
import datetime
import hashlib
import json
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
VENDOR = HERE / "Vendor" / "kenney"
LEDGER = HERE / "sources-kenney.json"

# Miniature-town kits for diorama maps: clean, saturated, model-like shapes.
KITS = ["city-kit-commercial", "city-kit-suburban", "city-kit-roads", "city-kit-industrial",
        "fantasy-town-kit", "castle-kit", "retro-urban-kit", "furniture-kit", "toy-car-kit", "food-kit", "brick-kit"]
PUBLISHED_COPIES = {"toy-car-kit": "https://opengameart.org/content/toy-car-kit",
                    "food-kit": "https://opengameart.org/content/food-kit"}


def md5(path):
    digest = hashlib.md5()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def extract(archive, target):
    with zipfile.ZipFile(archive) as z:
        for member in z.infolist():
            name = Path(member.filename)
            if name.is_absolute() or ".." in name.parts:
                raise ValueError(f"Unsafe path in {archive.name}: {member.filename}")
        z.extractall(target)


def archive_for(kit):
    found = sorted(VENDOR.glob(f"kenney_{kit}_*.zip")) + [VENDOR / f"{kit}.zip"]
    return next((p for p in found if p.exists()), None)


def register(kit, archive, ledger):
    page = f"https://kenney.nl/assets/{kit}"
    target = VENDOR / kit
    extract(archive, target)
    licence = next((p for p in target.rglob("*") if p.is_file() and p.name.lower().startswith("license")), None)
    text = licence.read_text(encoding="utf-8", errors="replace") if licence else ""
    if not ("CC0" in text or "Creative Commons Zero" in text):
        raise ValueError(f"{kit}: no CC0 statement in the archive's license")
    ledger[kit] = {
        "page": page,
        "author": "Kenney (www.kenney.nl)",
        "license": "CC0 1.0",
        "license_file": licence.relative_to(target).as_posix() if licence else None,
        "license_file_states_cc0": True,
        "retrieved": datetime.datetime.now(datetime.timezone.utc).date().isoformat(),
        "retrieved_by": PUBLISHED_COPIES.get(kit, page),
        "archive": archive.name,
        "archive_bytes": archive.stat().st_size,
        "archive_md5": md5(archive),
        "glb_models": len(list(target.rglob("*.glb"))),
        "modifications": "none yet; converted for the map builder by Tools/Art/Props",
    }
    print(f"{kit:22s} {archive.stat().st_size / 1e6:6.1f} MB  {ledger[kit]['glb_models']:4d} GLB  "
          f"licence file {'states CC0' if ledger[kit]['license_file_states_cc0'] else 'NOT CONFIRMED'}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--offline", action="store_true")
    args = parser.parse_args()
    ledger = json.loads(LEDGER.read_text(encoding="utf-8")) if LEDGER.exists() else {}
    if args.offline:
        bad = [k for k, r in ledger.items() if not (VENDOR / r["archive"]).exists() or
               md5(VENDOR / r["archive"]) != r["archive_md5"]]
        print(f"{len(ledger)} kits checked, {len(bad)} problems {bad}")
        sys.exit(1 if bad else 0)
    missing = []
    for kit in KITS:
        archive = archive_for(kit)
        if archive is None:
            missing.append(kit)
            continue
        if kit in ledger and ledger[kit]["archive_md5"] == md5(archive):
            continue
        register(kit, archive, ledger)
        LEDGER.write_text(json.dumps(dict(sorted(ledger.items())), ensure_ascii=False, indent=2) + "\n",
                          encoding="utf-8")
    if missing:
        print("Download by hand and save into", VENDOR)
        for kit in missing:
            print(f"  https://kenney.nl/assets/{kit}  ->  {kit}.zip")


if __name__ == "__main__":
    main()
