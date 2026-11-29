"""Fit the editable Blender head into the runner's single gameplay mesh and texture."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import numpy as np
from PIL import Image


TOOLS = Path(__file__).resolve().parent


def blender_executable():
    configured = os.environ.get("BLENDER_EXE") or shutil.which("blender")
    if configured:
        return configured
    for directory, pattern in (
        ("ProgramFiles", "Blender Foundation/Blender */blender.exe"),
        ("LOCALAPPDATA", "MapwarTools/blender-*/blender.exe"),
    ):
        root = os.environ.get(directory)
        if root:
            path = next(iter(sorted(Path(root).glob(pattern), reverse=True)), None)
            if path:
                return str(path)
    raise FileNotFoundError("Install Blender or set BLENDER_EXE to its executable to rebuild the runner.")


def build_head(model):
    with tempfile.TemporaryDirectory(prefix="mapwar-head-") as directory:
        destination = Path(directory)
        subprocess.run([
            blender_executable(), "--background", str(TOOLS / "Art" / "Runner.blend"),
            "--python-exit-code", "1", "--python", str(TOOLS / "export_runner_head.py"),
            "--", str(destination),
        ], check=True)
        # Body charts keep their pixel positions. Stack the two native-resolution
        # head images in the right column and normalize UVs after all parts are built.
        left, top = 1072, 520
        iris_path = destination / "iris.png"
        iris_size = None
        with Image.open(destination / "paint.png") as paint:
            if iris_path.exists():
                with Image.open(iris_path) as iris:
                    iris_size = np.array(iris.size)
                    top = iris.height + 16
                    size = (max(model.image.width, left + max(iris.width, paint.width) + 8),
                            max(model.image.height, top + paint.height + 8))
                    expanded = Image.new("RGB", size)
                    expanded.paste(model.image)
                    expanded.paste(iris.convert("RGB"), (left, 8))
                    model.image = expanded
            if left + paint.width > model.image.width or top + paint.height > model.image.height:
                raise ValueError("The head paint exceeds the reserved space in the runner atlas.")
            model.image.paste(paint.convert("RGB"), (left, top))
            size = np.array(paint.size)
        with np.load(destination / "mesh.npz") as mesh:
            pixels = mesh["uv"] * size + (left, top)
            if iris_size is not None:
                for name, (start, count) in zip(mesh["part_names"], mesh["part_ranges"]):
                    if name.startswith("Base | painted iris "):
                        ids = np.unique(mesh["triangles"][start:start + count])
                        pixels[ids] = mesh["uv"][ids] * iris_size + (left, 8)
            uv = pixels / model.uv_size
            names = mesh["bone_names"].tolist()
            hair_names = names[2:]
            for name, parent, pivot in zip(hair_names, mesh["hair_parents"], mesh["hair_pivots"]):
                model.bone(name, str(parent), pivot)
            offset = len(model.vertices)
            if mesh["lighting"].size:
                model.head_lighting = [(0., 0., .5)] * offset + mesh["lighting"].tolist()
            for position, texcoord, joints, weights in zip(mesh["position"], uv, mesh["joints"], mesh["weights"]):
                model.vertex(position, texcoord, {names[j]: w for j, w in zip(joints, weights) if w > 0})
            face_offset = len(model.faces)
            model.triangle_ranges.update({
                name: [face_offset + start, count]
                for name, (start, count) in zip(mesh["part_names"].tolist(), mesh["part_ranges"].tolist())
            })
            model.faces.extend((mesh["triangles"] + offset).tolist())

