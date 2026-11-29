"""Bundle the notices for the Win64 crates selected by Cargo.lock."""

import json
from pathlib import Path
import sys
from zipfile import ZipFile, ZIP_DEFLATED


def main(metadata, output):
    packages = sorted(json.loads(Path(metadata).read_text(encoding="utf-8-sig"))["packages"],
                      key=lambda p: (p["name"], p["version"]))
    index = ["Mapwar P2P transport / Rust dependencies for Windows x64", ""]
    with ZipFile(output, "w", ZIP_DEFLATED, strict_timestamps=False) as archive:
        for p in packages:
            if not p["source"]:
                continue
            key = f"{p['name']}-{p['version']}"
            root = Path(p["manifest_path"]).parent
            index.extend([key + "  " + (p["license"] or ""),
                          ", ".join(p["authors"]), p["repository"] or p["source"], ""])
            for file in root.rglob("*"):
                if file.is_file() and file.name.lower().startswith(("license", "licence", "copying", "notice", "copyright", "unlicense")):
                    archive.write(file, key + "/" + file.relative_to(root).as_posix())
        archive.writestr("INDEX.txt", "\n".join(index))


if __name__ == "__main__":
    main(*sys.argv[1:])
