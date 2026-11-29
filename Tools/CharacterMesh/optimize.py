"""Bake a gameplay mesh from the complete, single-skin GLB produced by either character exporter."""

# /// script
# dependencies = ["numpy", "pillow", "scipy", "filelock"]
# ///
import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from io import BytesIO
from pathlib import Path

import numpy as np
from atlas import pixels, repair_uv
from filelock import FileLock
from PIL import Image
from publish import BUDGET

HERE = Path(__file__).resolve().parent
DTYPE = {5121: 'u1', 5123: '<u2', 5125: '<u4', 5126: '<f4'}
WIDTH = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


class Character:
    def __init__(self, source):
        raw = source.read_bytes()
        (size,) = struct.unpack_from('<I', raw, 12)
        self.doc = json.loads(raw[20 : 20 + size])
        self.binary = memoryview(raw)[28 + size :]
        (mesh,) = self.doc['meshes']
        (self.primitive,) = mesh['primitives']
        self.ranges = mesh.get('extras', {}).get('triangleRanges', {})
        self.attrs = {name: self.field(index) for name, index in self.primitive['attributes'].items()}
        self.tri = self.field(self.primitive['indices']).reshape(-1, 3)
        (skin,) = self.doc['skins']
        self.bones = np.array([self.doc['nodes'][i]['name'] for i in skin['joints']])
        (image,) = self.doc['images']
        self.atlas = np.asarray(Image.open(BytesIO(self.view(image['bufferView']))).convert('RGBA'))

    def view(self, index):
        v = self.doc['bufferViews'][index]
        start = v.get('byteOffset', 0)
        return self.binary[start : start + v['byteLength']]

    def field(self, index):
        a = self.doc['accessors'][index]
        return np.frombuffer(
            self.view(a['bufferView']),
            dtype=DTYPE[a['componentType']],
            count=a['count'] * WIDTH[a['type']],
            offset=a.get('byteOffset', 0),
        ).reshape(a['count'], -1)

    def encode(self, vertices, uv, tri):
        updates = {}

        def put(index, values):
            a = self.doc['accessors'][index]
            a['count'] = len(values)
            updates[a['bufferView']] = np.ascontiguousarray(
                values, dtype=DTYPE[a['componentType']]
            ).tobytes()
            if 'min' in a or 'max' in a:
                a.update(min=values.min(axis=0).tolist(), max=values.max(axis=0).tolist())

        for name, index in self.primitive['attributes'].items():
            put(index, uv if name == 'TEXCOORD_0' else self.attrs[name][vertices])
        index = self.primitive['indices']
        if len(vertices) > 65535 and self.doc['accessors'][index]['componentType'] == 5123:
            self.doc['accessors'][index]['componentType'] = 5125
        put(index, tri.reshape(-1, 1))
        binary = bytearray()
        for i, v in enumerate(self.doc['bufferViews']):
            data = updates[i] if i in updates else self.view(i)
            binary.extend(bytes(-len(binary) % 4))
            v.update(byteOffset=len(binary), byteLength=len(data))
            binary.extend(data)
        self.doc['buffers'][0]['byteLength'] = len(binary)
        binary.extend(bytes(-len(binary) % 4))
        meta = json.dumps(self.doc, separators=(',', ':')).encode()
        meta += b' ' * (-len(meta) % 4)
        return (
            struct.pack('<4sIIII', b'glTF', 2, 28 + len(meta) + len(binary), len(meta), 0x4E4F534A)
            + meta
            + struct.pack('<I4s', len(binary), b'BIN\0')
            + binary
        )


def regions(model, profile):
    t, attrs = model.tri, model.attrs
    primary = model.bones[attrs['JOINTS_0'][:, 0]]
    head = (primary[t] == 'Head').sum(1) >= 2
    labels = np.where(head, 'head', 'clothing').astype(object)
    if '_MAPWAR_LIGHTING' in attrs:
        role = attrs['_MAPWAR_LIGHTING'][t[:, 0], 0]
        labels[role > 0.2] = 'skin'
        labels[role > 0.5] = 'face'
        labels[role > 0.9] = 'hair'
    else:
        # Older studio exports have no portrait roles. Use the rig for the ponytail, fringe and hands.
        hair = np.char.startswith(primary, 'Hair.')
        hands = np.char.startswith(primary, 'Hand') | np.isin(
            np.char.rstrip(primary, '1234LR'), ['Thumb', 'Index', 'Middle', 'Ring', 'Little']
        )
        sleeve_bones = np.isin(model.bones, ['ArmL', 'ArmR', 'ForearmL', 'ForearmR'])
        sleeve_weight = (sleeve_bones[attrs['JOINTS_0']] * attrs['WEIGHTS_0']).sum(axis=1)
        labels[sleeve_weight[t].mean(axis=1) > 0.12] = 'sleeves'
        labels[hands[t].sum(1) >= 2] = 'hands'
        labels[hair[t].sum(1) >= 2] = 'hair'
        head_center = attrs['POSITION'][t[head]].mean(axis=1)
        face = (
            np.flatnonzero(head)[head_center[:, 2] > np.median(head_center[:, 2])] if head.any() else []
        )
        labels[face] = 'face'
    if profile == 'lumen':
        # The bow, blouse and vest are separate closely spaced surfaces on the chest.
        chest = (primary[t] == 'Chest').sum(1) >= 2
        labels[chest & (labels == 'clothing')] = 'bodice'
    if profile == 'runner':
        uv = attrs['TEXCOORD_0']
        # This already compact sleeve and glove appear inches from the first-person camera.
        limb = np.isin(
            np.char.rstrip(primary, '1234LR'),
            ['Hand', 'Forearm', 'Thumb', 'Index', 'Middle', 'Ring', 'Little'],
        )
        for side in ('L', 'R'):
            labels[(limb & np.char.endswith(primary, side))[t].all(1)] = 'view arms'
        legacy = np.isin(primary[t], ['HandR', 'Pulse']).all(1) & (np.ptp(uv[t], axis=1) < 1e-7).all(1)
        labels[legacy] = 'marker'
    for name, (first, count) in model.ranges.items():
        labels[first : first + count] = name
    return labels


def budgets(profile, labels, ranges):
    counts = dict(zip(*np.unique(labels, return_counts=True)))
    # Nox uses the budget from the reviewed 30k comparison. For Runner preserve the independently
    # validated eyelid/iris surfaces and the removable original marker. Redistribute unused slots.
    plans = {
        'nox': {'face': 2285, 'skin': 1700, 'head': 5300, 'clothing': 7900, 'hair': 12815},
        'runner': {'face': 1, 'skin': 1, 'head': 1100, 'clothing': 4300, 'hair': 7200},
        'lumen': {
            'face': 5600,
            'head': 4000,
            'hair': 7000,
            'hands': 2700,
            'sleeves': 4200,
            'clothing': 4800,
            'bodice': 5200,
        },
    }
    plan = plans.get(profile, plans['lumen'])
    exact = set(ranges)
    if profile == 'runner':
        exact.update(['face', 'skin', 'marker', 'view arms'])
    targets = {k: int(n) for k, n in counts.items() if k in exact}
    remaining = max(0, BUDGET - sum(targets.values()))
    pending = {k: plan.get(k, 1000) for k in counts if k not in exact}
    while pending:
        total = sum(pending.values())
        shares = {k: remaining * w / total for k, w in pending.items()}
        small = [k for k, s in shares.items() if counts[k] <= s]
        if not small:
            for k, s in shares.items():
                targets[k] = max(1, round(s))
            break
        for k in small:
            targets[k] = int(counts[k])
            remaining -= targets[k]
            del pending[k]
    return targets


def bake(source, profile):
    model = Character(source)
    if len(model.tri) <= BUDGET:
        return source.read_bytes()
    attrs = model.attrs
    uv = attrs['TEXCOORD_0']
    lighting = attrs.get('_MAPWAR_LIGHTING', np.zeros((len(uv), 3)))
    weights, joints = attrs['WEIGHTS_0'], attrs['JOINTS_0'].astype('d')
    motion = (weights[:, :, None] * np.sin(joints[:, :, None] * np.arange(1, 4) * 2.39996)).sum(1)
    colors = pixels(model.atlas, uv * np.array(model.atlas.shape[1::-1], dtype='f4'))[:, :3] / 255.0
    features = np.column_stack(
        (
            attrs['NORMAL'],
            uv,
            colors,
            motion,
            attrs.get('_MAPWAR_SKIRT', np.zeros(len(uv))),
            lighting[:, 1],
        )
    )
    labels = regions(model, profile)
    targets = budgets(profile, labels, model.ranges)
    groups = list(targets)
    projected = model.doc['asset'].get('generator') == 'Mapwar studio export'
    # Keep the separate blouse, vest and cuff texture islands on Lumen's overlapping clothing.
    preserve_charts = {'sleeves', 'hands'} if profile == 'lumen' else set()
    with tempfile.TemporaryDirectory(prefix='mapwar-mesh-') as folder:
        work = Path(folder)
        attrs['POSITION'].astype('<f4').tofile(work / 'positions')
        features.astype('<f4').tofile(work / 'features')
        batches = [model.tri[labels == name] for name in groups]
        np.concatenate(batches).astype('<u4').tofile(work / 'indices')
        request = {
            'groups': [
                {
                    'count': len(batch),
                    'target': targets[name],
                    'seams': name in preserve_charts,
                    'layered': name == 'bodice',
                }
                for batch, name in zip(batches, groups)
            ],
            'weights': [0.08] * 3 + [1.4] * 2 + [0.07] * 3 + [0.035] * 3 + [0.09, 0.04],
            'permissive': projected,
        }
        (work / 'request.json').write_text(json.dumps(request))
        subprocess.run(['node', str(HERE / 'simplify.mjs'), folder], check=True)
        low = np.fromfile(work / 'result', dtype='<u4').reshape(-1, 3)
        counts = json.loads((work / 'counts.json').read_text())
    offset = 0
    for name, count in zip(groups, counts):
        if name in model.ranges:
            model.ranges[name] = [offset, count]
        offset += count
    if projected:
        keep_charts = []
        if '_MAPWAR_LIGHTING' in attrs and not preserve_charts:
            source_region = lighting[model.tri[:, 0], 0]
            low_region = lighting[low[:, 0], 0]
        else:
            source_region = np.empty(len(labels), int)
            for i, group in enumerate(groups):
                source_region[labels == group] = i
                if group in preserve_charts:
                    keep_charts.append(i)
            low_region = np.repeat(np.arange(len(groups)), counts)
        vertices, uv, tri = repair_uv(
            attrs['POSITION'],
            attrs['NORMAL'],
            uv,
            model.tri,
            source_region,
            low,
            low_region,
            model.atlas,
            keep_charts,
        )
    else:
        vertices, inv = np.unique(low, return_inverse=True)
        uv, tri = uv[vertices], inv.reshape(-1, 3)
    print(
        f'{profile}: {len(model.tri):,} -> {len(tri):,} triangles, {len(vertices):,} vertices',
        flush=True,
    )
    model.doc['asset'].setdefault('extras', {})['mapwarGameMesh'] = {
        'target': BUDGET,
        'triangles': len(tri),
    }
    return model.encode(vertices, uv, tri)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--profile', help='character ID, defaults to the output filename')
    parser.add_argument(
        '--view-arms', type=Path, help='also bake the matching first-person sleeves and grips'
    )
    args = parser.parse_args()
    profile = args.profile or args.destination.stem.lower()
    with tempfile.TemporaryDirectory(dir=args.destination.parent) as directory:
        work = Path(directory)
        body = work / 'body.glb'
        body.write_bytes(bake(args.source, profile))
        if not args.view_arms:
            os.replace(body, args.destination)
            return
        # Finish both outputs before publishing either. Grip geometry uses the same baked skin.
        sys.path.insert(0, str(HERE.parent / 'MotionLibrary'))
        from first_person import build_marker

        arms = work / 'arms.glb'
        build_marker(profile, source=body, destination=arms)
        key = hashlib.sha256(os.fsencode(os.path.normcase(args.destination.resolve()))).hexdigest()
        with FileLock(Path(tempfile.gettempdir()) / ('mapwar-mesh-' + key + '.lock')):
            previous = work / 'previous-arms.glb'
            if args.view_arms.exists():
                shutil.copyfile(args.view_arms, previous)
            os.replace(arms, args.view_arms)
            try:
                os.replace(body, args.destination)
            except OSError:
                if previous.exists():
                    os.replace(previous, args.view_arms)
                else:
                    args.view_arms.unlink()
                raise


if __name__ == '__main__':
    main()
