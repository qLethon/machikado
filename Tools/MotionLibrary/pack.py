"""Bake one self-contained MWM1 game bank per rig and audition choice."""
import argparse
from contextlib import ExitStack
from io import BytesIO
from tempfile import NamedTemporaryFile
import json
from pathlib import Path
import os
import struct

import numpy as np
from bake import Baker, crouch_posture, running_loop, pencil_locomotion
from prepare import SAMPLES
from grip import DIGITS
from expand import items
from jobs import jobs
from armed_jobs import performance,description
from choices import CHOICES, DEFAULT_CHOICE, RIGS

REPO = Path(__file__).resolve().parents[2]
DATA = REPO/"Content/District/FPS"
STUDIO = Path.home()/"Unreal Projects/MotionLab59/SourceAssets/GameMotionStudio"

def label(s):
    b=s.encode("ascii")
    return bytes([len(b)])+b

def gltf(rig):
    with (DATA/(rig.lower()+".glb")).open("rb") as f:
        header=f.read(20)
        return json.loads(f.read(struct.unpack_from("<I",header,12)[0]))

def record(baker,c,index,source,slot):
    key=f"{source}/{c['take']}-{slot}"
    _,rot,pos,scale=baker.bake({**c,"take":key,"style":slot})
    channels=[(b,0,a) for b,a in rot.items() if not b.startswith("Prop") or b=="PropRotor"]
    channels.append(("Pelvis",1,pos["Pelvis"]-baker.v["Pelvis"]))
    if c.get("weapon"):
        prop="Prop"+c["weapon"]
        channels.extend([("Accessory",0,rot[prop]),("Accessory",1,pos["Accessory"]),("Accessory",2,scale[prop][:,:1])])
    f=BytesIO()
    f.write(label(c["id"])+struct.pack("<HBH",c["ticks"],bool(c.get("loop")),len(channels)))
    for bone,kind,rows in channels:
        a=np.asarray(rows,dtype="<f4")
        assert np.isfinite(a).all(), (c["id"],bone)
        if np.all(a==a[0]):a=a[:1]
        f.write(struct.pack("<BBH",index[bone],kind,len(a))+a.tobytes())
    return f.getvalue()

def pack(task):
    rig,choices,studio=task
    slot="ABC".index(choices[0][-1])
    baker=Baker(gltf(rig))
    joints=["Pelvis","Chest","Head"]+[b+s for s in "LR" for b in ("Thigh","Shin","Foot","Arm","Forearm","Hand")]
    joints += ["Accessory","PropRotor"] + [b for b in baker.v if b.startswith(("Hair.Pony.","Hair.Back."))]
    joints += [d+str(i)+s for s in 'RL' for d in DIGITS for i in (1,2,3)]
    index={b:i for i,b in enumerate(joints)}
    assert len(index)==len(joints)<256
    folder=Path(studio)/"Banks"
    folder.mkdir(exist_ok=True,parents=True)
    header=b"MWM1"+struct.pack("<BH",len(joints),len(items))+b"".join(map(label,joints))
    outputs={}
    try:
        with ExitStack() as files:
            for choice in choices:
                f=files.enter_context(NamedTemporaryFile(dir=folder,delete=False,suffix=".tmp"))
                f.write(header)
                outputs[choice]=f
            for c in items:
                records={}
                for choice,f in outputs.items():
                    model=choice[:-1]
                    source=model if not c.get('weapon') and (SAMPLES/model/(c['take']+'-0.npz')).is_file() else 'Kimodo'
                    if source not in records:records[source]=record(baker,c,index,source,slot)
                    f.write(records[source])
        for choice,f in outputs.items():
            os.replace(f.name,folder/(rig+"-"+choice+".bin"))
    finally:
        for f in outputs.values():Path(f.name).unlink(missing_ok=True)
    return rig+" "+", ".join(choices)

def build_index(studio):
    lookup={j["id"]:j for j in jobs}
    clips=[{**c, "prompt":lookup[c["take"]]["prompt"], "seed":lookup[c["take"]]["seed"]} for c in items]
    for clip in clips:
        clip['kimodoOnly']=not (SAMPLES/'HY'/(clip['take']+'-0.npz')).is_file()
        if clip['kind'] in ('down','up','low','lowready'):clip['kimodoActing']=lookup['Crouch']
        elif crouch_posture(clip):clip['kimodoPosture']=lookup['Crouch']
        if running_loop(clip):clip['kimodoActing']=lookup['LightRun']
        if pencil_locomotion(clip):clip['kimodoActing']=lookup['PencilRun']
        if clip.get('weapon'):
            action,_=performance(clip)
            job=description(action)
            clip.update(kimodoOnly=True,kimodoActing=job,prompt=job['prompt'],seed=job['seed'])
    (studio/"catalog.json").write_text(json.dumps(clips,ensure_ascii=False,separators=(",",":")),encoding="utf8")

if __name__=="__main__":
    from concurrent.futures import ProcessPoolExecutor, as_completed
    ap=argparse.ArgumentParser()
    ap.add_argument("--model",choices=["Kimodo","HY"])
    ap.add_argument("--studio",type=Path,default=STUDIO)
    ap.add_argument("--default",action="store_true")
    args=ap.parse_args()
    args.studio.mkdir(exist_ok=True,parents=True)
    build_index(args.studio)
    variants=[v for v in CHOICES if not args.model or v.startswith(args.model)]
    if args.default and DEFAULT_CHOICE not in variants:
        variants.append(DEFAULT_CHOICE)
    tasks=[(rig,[v for v in variants if v[-1]==slot],str(args.studio)) for slot in "ABC" for rig in RIGS]
    with ProcessPoolExecutor(max_workers=3) as pool:
        for f in as_completed([pool.submit(pack,t) for t in tasks]):print(f.result(),flush=True)
    if args.default:
        import shutil
        for rig in RIGS:
            shutil.copyfile(args.studio/"Banks"/(f"{rig}-{DEFAULT_CHOICE}.bin"),DATA/("motion-"+rig.lower()+".bin"))
