"""Align the two source skeletons to the game's common Y-up character frame."""
import os
from pathlib import Path
import numpy as np
from scipy.spatial.transform import Rotation

HERE = Path(__file__).parent
SAMPLES = HERE / "Samples"
PARENTS = [-1,0,0,0,1,2,3,4,5,6,7,8,9,9,9,12,13,14,16,17,18,19]
NAMES = "Hips LeftLeg RightLeg Spine1 LeftShin RightShin Spine2 LeftFoot RightFoot Chest LeftToeBase RightToeBase Neck1 LeftShoulder RightShoulder Head LeftArm RightArm LeftForeArm RightForeArm LeftHand RightHand".split()

def basis(hips):
    left = hips.copy()
    left[1] = 0
    left /= np.linalg.norm(left)
    return np.stack((left, [0,1,0], np.cross(left, [0,1,0])))

def compact(raw, model):
    if model == "Kimodo":
        local, rest, parents = raw["local"], raw["rest"], raw["parents"]
        world = local.copy()
        points = np.zeros(local.shape[:2]+(3,))
        for i,parent in enumerate(parents):
            if parent < 0 or parent == i:
                points[:,i] = raw["root"]
            else:
                world[:,i] = world[:,parent] @ local[:,i]
                points[:,i] = points[:,parent] + np.einsum("nij,j->ni", world[:,parent], rest[i]-rest[parent])
        indices = [list(raw["names"]).index(name) for name in NAMES]
        rest_normal = basis(rest[indices[1]] - rest[indices[2]])
        points, world = points[:,indices], world[:,indices] @ rest_normal.T
    else:
        points = raw["joints"][:,:22]
        world = raw["rot"].copy()
        for i,p in enumerate(PARENTS):
            if p >= 0: world[:,i] = world[:,p] @ world[:,i]
    normal = basis(points[0,1]-points[0,2])
    points = (points-points[0,0]) @ normal.T
    world = normal @ world
    quat = Rotation.from_matrix(world.reshape(-1,3,3)).as_quat().reshape(len(points),22,4)
    assert np.isfinite(quat).all() and np.isfinite(points).all()
    return dict(points=points.astype("<f2"), quat=quat.astype("<f2"))

def prepare(work):
    from jobs import jobs
    for model, folder in (("HY", "hy"), ("Kimodo", "kim")):
        dest = SAMPLES / model
        dest.mkdir(parents=True, exist_ok=True)
        for j in jobs:
            for slot in range(3):
                name = f"{j['id']}-{slot}.npz"
                target = dest/name
                if target.exists() or not (work/folder/name).exists(): continue
                with np.load(work/folder/name) as raw:
                    assert str(raw["prompt"]) == j["prompt"]
                    result = compact(raw, model)
                with target.with_suffix(".tmp").open("wb") as f:
                    np.savez_compressed(f, **result)
                os.replace(target.with_suffix(".tmp"), target)

if __name__ == "__main__":
    import sys
    prepare(Path(sys.argv[1]))
