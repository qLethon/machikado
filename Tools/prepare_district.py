"""Prepare the exact render vertices and walking indices used by the Windows game."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

FORMAT = b"MWP1"
ROOT = Path(__file__).resolve().parent.parent


def prepare(folder, helper):
    folder = Path(folder)
    packed = (folder / "district.mesh").read_bytes()
    with (folder / "district.nav").open("rb") as f:
        nav, width = struct.unpack("<4sI", f.read(8))
    measured = int(nav != b"MWN1")
    metadata = json.loads((folder / "district.json").read_text(encoding="utf-8-sig"))
    uses = bytearray()
    compressed_mesh = packed[:4] == b"MWZ4"
    header = zlib.decompressobj().decompress(memoryview(packed)[8:], 8) if compressed_mesh else packed[:8]
    count, = struct.unpack_from("<I", header, 4)
    for tag, key in enumerate(("indoor_batches", "indoor_door_batches"), 1):
        for batch in metadata.get(key, ()):
            if not uses:
                uses = bytearray(count)
            uses[batch] = tag
    key = hashlib.sha1(packed)
    key.update(struct.pack("<II", width, measured))
    key.update(uses)
    signature = FORMAT + key.digest()
    target = folder / "district.prep"
    if target.is_file():
        with target.open("rb") as f:
            header = f.read(48)
            if (len(header) == 48 and header[:24] == signature and
                    hashlib.file_digest(f, "sha1").digest() == header[28:48]):
                return
    mesh = zlib.decompress(memoryview(packed)[8:]) if compressed_mesh else packed
    with tempfile.TemporaryFile() as raw:
        subprocess.run([str(helper), str(width), str(measured)], check=True,
                       input=struct.pack("<I", len(mesh)) + mesh + uses, stdout=raw)
        size = raw.tell()
        raw.seek(0)
        compressed = zlib.compress(raw.read(), 1)
    with tempfile.NamedTemporaryFile(dir=folder, delete=False, suffix=".tmp") as f:
        name = f.name
        try:
            f.write(signature + struct.pack("<I", size) + hashlib.sha1(compressed).digest() + compressed)
            f.close()
            os.replace(name, target)
        finally:
            Path(name).unlink(missing_ok=True)


def build_helper():
    source = ROOT / "Tools/Build/prepare_district.cpp"
    headers = ROOT / "Source/Mapwar"
    sources = [source, *(headers / n for n in ("DistrictPrepared.h", "District.h", "WorldCollision.h",
                                               "DistrictCollisionInput.h", "StreetRoutes.h", "PulseTrail.h"))]
    signature = hashlib.sha256(b"".join(p.read_bytes() for p in sources)).hexdigest()
    helper = ROOT / "Binaries/DistrictBuilder/MapwarPrepare.exe"
    stamp = helper.with_suffix(".version")
    if helper.exists() and stamp.exists() and stamp.read_text() == signature:
        return helper
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-products", "*", "-requires",
                                  "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property",
                                  "installationPath"], text=True).strip()
    vc = Path(vs) / "Common7/Tools/VsDevCmd.bat"
    with tempfile.TemporaryDirectory() as d:
        # Pass paths through the process environment so non-ASCII checkout names survive cmd's code page.
        script = Path(d) / "compile.cmd"
        script.write_text('@call "%MAPWAR_VC%" -no_logo -arch=x64 >nul\n'
                          '@cl /nologo /O2 /EHsc /utf-8 /std:c++20 /MT /I"%MAPWAR_HEADERS%" "%MAPWAR_SOURCE%" /Fe:prepared.exe\n',
                          encoding="ascii")
        subprocess.run([os.environ["COMSPEC"], "/d", "/c", str(script)], cwd=d, check=True,
                       env={**os.environ, "MAPWAR_VC": str(vc), "MAPWAR_HEADERS": str(headers), "MAPWAR_SOURCE": str(source)})
        import shutil
        helper.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(Path(d) / "prepared.exe", helper)
    stamp.write_text(signature)
    return helper


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    helper = build_helper()
    for path in sorted(args.folder.rglob("district.mesh")):
        prepare(path.parent, helper)
