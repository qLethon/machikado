# /// script
# requires-python = ">=3.11,<3.15"
# dependencies = ["pyinstaller>=6.15,<7", "numpy", "scipy", "shapely>=2", "pillow", "lxml", "requests", "mapbox-earcut", "mapbox-vector-tile>=2,<3", "moderngl"]
# ///
"""Package the existing generator so players can start it without installing Python."""

import hashlib
import os
from pathlib import Path
import subprocess
import sys
import PyInstaller.__main__
from district_cache import GENERATOR_MODULES, revision


tools = Path(__file__).resolve().parent
root = tools.parent
sources = [tools / (name + ".py") for name in ("pin_worker", "prepare_district", "pin_coverage", "coverage_wall", "district_cache", *GENERATOR_MODULES)]


def source_version():
    return hashlib.sha256(b"".join(p.read_bytes() for p in [*sources, Path(__file__)])).hexdigest()


digest = source_version()
out = root / "Binaries" / "DistrictBuilder"
stamp = out / "source.version"
if not (out / "DistrictBuilder.exe").exists() or not stamp.exists() or stamp.read_text() != digest:
    work = root / "Intermediate" / "PinWorker"
    work.mkdir(parents=True, exist_ok=True)
    # A source change must also rebuild the embedded Python bytecode, even for edits with the same timestamp.
    os.environ["PYINSTALLER_CONFIG_DIR"] = str(work / "cache")
    PyInstaller.__main__.run([
        "--name", "DistrictBuilder", "--onedir", "--clean", "--noconfirm", "--noupx", "--log-level", "WARN",
        "--distpath", str(out.parent), "--workpath", str(work), "--specpath", str(work),
        "--collect-submodules", "mapbox_vector_tile", "--exclude-module", "matplotlib",
        *[arg for source in sources for arg in ("--add-data", f"{source};.")],
        str(tools / "pin_worker.py")
    ])
    if source_version() != digest:
        raise RuntimeError("District generator sources changed during packaging. Run the build again.")
    packed_revision = subprocess.check_output([out / "DistrictBuilder.exe", "--revision"], text=True).strip()
    if packed_revision != revision():
        raise RuntimeError(f"Packaged worker reports an unexpected map revision: {packed_revision}")
    stamp.write_text(digest)
print(out, file=sys.stderr)
