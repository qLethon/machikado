"""Generate three real Kimodo variations and retain their model-space source motion."""
import argparse
import os
from pathlib import Path
import re
import sys

import numpy as np

from jobs import jobs,armed_performances
from prepare import SAMPLES, compact


def save_take(raw, job, slot, destination):
    data = compact(raw, 'Kimodo')
    destination.mkdir(parents=True, exist_ok=True)
    path = destination / f"{job['id']}-{slot}.npz"
    temporary = path.with_suffix('.tmp')
    with temporary.open('wb') as stream:
        np.savez_compressed(stream, **data, model='Kimodo-SOMA-RP-v1.1', prompt=job['prompt'],
                            seed=job['seed'], variation=slot+1, fps=30)
    os.replace(temporary, path)
    return path


def engine_api(engine, project, device):
    animation = engine / 'Engine/Plugins/Experimental/Animation'
    plugin = animation / 'Kimodo/Content/Python'
    sys.path[:0] = [str(plugin/'kimodo'), str(animation/'AnimGenOffline/Content/Python'),
                    *(str(p) for p in (plugin/'Lib/wheels').glob('*.whl'))]
    if not os.environ.get('HF_TOKEN'):
        prefs = project/'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
        settings = prefs.read_text(encoding='utf-8-sig') if prefs.exists() else ''
        match = re.search(r'^HuggingFaceToken=(hf_[A-Za-z0-9]+)', settings, re.M)
        if match:
            os.environ['HF_TOKEN'] = match.group(1)
    os.environ.update(KIMODO_DEVICE=device, KIMODO_TEXT_ENCODER_DEVICE=device, TEXT_ENCODER_MODE='local')
    os.environ.setdefault('KIMODO_TEXT_ENCODER_CACHE_DIR', str(project/'Intermediate/AnimGenOffline/KimodoTextEncoderCache'))
    import kimodo_generate as gen
    return gen


def infer(gen, request):
    variations = {}
    original = gen._build_rotations_array

    def capture(output, skeleton, frames, slot, buffer):
        original(output, skeleton, frames, slot, buffer)
        def array(tensor):
            return tensor.detach().cpu().numpy().copy()
        variations[slot] = dict(names=np.array(skeleton.bone_order_names), parents=array(skeleton.joint_parents),
                                rest=array(skeleton.neutral_joints), local=array(output['local_rot_mats'][slot]),
                                root=array(output['root_positions'][slot]))

    gen._build_rotations_array = capture
    try:
        result = gen.infer_only(request)
    finally:
        gen._build_rotations_array = original
    if result['result_code'] or set(variations) != {0,1,2}:
        raise RuntimeError(f"Kimodo generation failed (result {result['result_code']}, {len(variations)} takes)")
    return [variations[i] for i in range(3)]


def generate(job, engine, project, device, destination):
    gen = engine_api(engine, project, device)
    variations = infer(gen, dict(description=job['prompt'], num_frames=round(30*job['seconds']),
                                 frame_rate=30, random_seed=job['seed'], num_variations=3,
                                 use_trajectory=False, post_processing=False, diffusion_steps=100,
                                 text_encoder_precision='nf4'))
    for slot, raw in enumerate(variations):
        print(save_take(raw, job, slot, destination))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    armed=armed_performances()
    parser.add_argument('job', choices=[job['id'] for job in jobs]+list(armed))
    parser.add_argument('--engine', type=Path, default=Path('C:/Program Files/Epic Games/UE_5.9'))
    parser.add_argument('--project', type=Path, default=Path.home()/'Unreal Projects/MotionLab59')
    parser.add_argument('--device', choices=('cuda','cpu'), default='cuda')
    parser.add_argument('--output', type=Path, default=SAMPLES/'Kimodo')
    args = parser.parse_args()
    if args.job in armed:
        from generate_armed import generate_one
        c=armed[args.job]
        generate_one(engine_api(args.engine,args.project,args.device),c,args.output/'Armed'/c['weapon']/(args.job+'.npz'))
    else:
        generate(next(job for job in jobs if job['id']==args.job), args.engine, args.project, args.device, args.output)
