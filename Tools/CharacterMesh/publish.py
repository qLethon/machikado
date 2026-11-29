"""Shared final export step for the Blender studio and the procedural Runner."""

import hashlib
import json
import struct
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
GAME_MODELS = HERE.parents[1] / 'Content/District/FPS'
BUDGET = 30000


def bake_file(source, destination, profile):
    command = [
        'uv',
        'run',
        str(HERE / 'optimize.py'),
        str(source),
        str(destination),
        '--profile',
        profile,
    ]
    if destination == GAME_MODELS / (profile + '.glb'):
        suffix = '' if profile == 'runner' else '-' + profile
        command.extend(['--view-arms', str(destination.with_name('pulse-marker' + suffix + '.glb'))])
    subprocess.run(command, check=True)


def write_playable(destination, raw, profile):
    destination = Path(destination).resolve()
    with tempfile.TemporaryDirectory(prefix='mapwar-character-export-') as folder:
        source = Path(folder) / 'studio.glb'
        source.write_bytes(raw)
        bake_file(source, destination, profile)


def needs_bake(path):
    with path.open('rb') as f:
        header = f.read(20)
        (size,) = struct.unpack_from('<I', header, 12)
        doc = json.loads(f.read(size))
    (primitive,) = doc['meshes'][0]['primitives']
    count = doc['accessors'][primitive['indices']]['count'] // 3
    recorded = doc['asset'].get('extras', {}).get('mapwarGameMesh', {})
    # A deliberately retained eye surface may put a future character over the soft target.
    return count > BUDGET and recorded != {'target': BUDGET, 'triangles': count}


if __name__ == '__main__':
    # Direct GLB replacements can bypass Blender. Only read headers on an ordinary UE build.
    for profile in ('runner', 'lumen', 'nox'):
        path = GAME_MODELS / (profile + '.glb')
        if needs_bake(path):
            raw = path.read_bytes()
            folder = HERE.parents[1] / 'Saved/CharacterMesh'
            folder.mkdir(parents=True, exist_ok=True)
            source = folder / (profile + '-' + hashlib.sha256(raw).hexdigest() + '.glb')
            if not source.exists():
                with tempfile.NamedTemporaryFile(dir=folder, delete=False) as f:
                    f.write(raw)
                Path(f.name).replace(source)
            bake_file(source, path, profile)
