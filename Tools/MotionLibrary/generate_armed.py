"""Generate resumable three-take Kimodo performances conditioned on each Mapwar toy."""
import argparse
import hashlib
import os
from pathlib import Path
import time

import numpy as np
from scipy.spatial.transform import Rotation

from armed_jobs import description,left_contact,samples_path
from bake import Baker, mv
from jobs import armed_performances
from generate_kimodo import engine_api
from pack import gltf
from prepare import SAMPLES,basis

def axes(forward,across):
    forward=forward/np.linalg.norm(forward)
    across=across-forward*(forward@across)
    across=across/np.linalg.norm(across)
    return np.column_stack((forward,across,np.cross(forward,across)))

def frames_for(keys,values):
    flat=values.reshape(len(values),-1)
    times=np.linspace(0,1,len(values))
    return np.column_stack([np.interp(keys,times,v) for v in flat.T]).reshape((len(keys),)+values.shape[1:])

class WeaponTargets:
    def __init__(self,gen):
        self.rig=Baker(gltf('Nox'))
        sk=gen.SOMASkeleton30()
        gen._ensure_native_soma30_buffers(sk)
        self.idx=sk.bone_index
        self.rest=sk.neutral_joints.numpy()
        self.offsets=sk.global_rot_offsets.numpy()
        self.skeleton=sk
        self.floor=gen._neutral_hip_height(sk)
        i,r=self.idx,self.rest
        self.to_model=basis(r[i['LeftLeg']]-r[i['RightLeg']])
        self.scale=sum(np.linalg.norm(r[i[a]]-r[i[b]]) for a,b in
                       [('RightArm','RightForeArm'),('RightForeArm','RightHand')])/sum(
                       np.linalg.norm(self.rig.v[b]) for b in ['ForearmR','HandR'])

    def build(self,c,n):
        # Author the rigid prop on the reference rig without reading a generated
        # bank. This keeps inference repeatable after replacing the shipped clips.
        rig=self.rig
        _,rot,tr,_=rig.author({**c,'take':'Kimodo/'+c['take']+'-0','style':0})
        T=len(rot['Pelvis']); contact=left_contact(c,rot,rig)
        step=3 if c['weapon']=='Spade' or c['kind'] in ('fire','layer','burst') else 6
        keys=set(range(0,n,step))|{n-1}
        for change in np.flatnonzero(contact[1:]!=contact[:-1])+1:
            frame=round(change*(n-1)/(T-1))
            keys.update((max(0,frame-1),frame,min(n-1,frame+1)))
        frames=np.array(sorted(keys));u=frames/(n-1)
        rows=np.rint(u*(T-1)).astype(int)
        g={};p={}
        for j in ('Pelvis','Chest','ArmR','ArmL','ForearmR','ForearmL','HandR','HandL'):
            parent=rig.parents.get(j)
            base=g.get(parent,np.eye(3))
            g[j]=base@Rotation.from_quat(rot[j]).as_matrix()
            p[j]=p.get(parent,0)+mv(base,tr.get(j,rig.v[j]))
        i,r=self.idx,self.rest
        M=self.to_model
        yaw=g['Pelvis']
        root=(p['Pelvis']-rig.v['Pelvis'])*self.scale
        # Gameplay supplies travel for in-place clips. Reintroduce it in model
        # space so the generated run, strafe or leap has a meaningful direction.
        travel=np.array([c.get('dx',0),0,c.get('dz',0)],float)
        if c['kind'] in ('move','layer','jump','start','accelerate','stop','brake') and travel.any():
            travel/=np.linalg.norm(travel)
            speed={'Run':2.8,'Sprint':3.5,'Low':.70}.get(c.get('gait'),1.35)
            root=root+np.linspace(0,c['ticks']/60*speed,T)[:,None]*travel
        root=mv(M,root)+[0,self.floor,0]
        names=['Hips','LeftLeg','RightLeg']
        points=[root+mv(M@yaw@M.T,r[i[name]]) for name in names]
        mats=[M@yaw@M.T@self.offsets[i[name]] for name in names]
        # Map the game rig's chest-relative toy placement onto SOMA while
        # preserving the same rigid transform between the two gripping hands.
        chest=root+mv(M@yaw@M.T,r[i['Chest']]-r[i['Hips']])
        for s,side in [('R','Right'),('L','Left')]:
            hand=side+'Hand';joint='Hand'+s
            wrist=chest+mv(M,p[joint]-p['Chest'])*self.scale
            mid=r[i[hand+'MiddleEnd']]-r[i[hand]]
            thumb=r[i[hand+'ThumbEnd']]-r[i[hand]]
            palm=axes(rig.v['Middle1'+s],rig.v['Index1'+s]-rig.v['Little1'+s])
            m=M@g[joint]@palm@axes(mid,thumb).T
            for name in self.skeleton.expand_joint_names([hand])[1]:
                names.append(name)
                points.append(wrist+mv(m,r[i[name]]-r[i[hand]]))
                mats.append(m@self.offsets[i[name]])
        points=frames_for(u,np.stack(points,axis=1)).astype('f4')
        # Quaternion nearest-neighbour at these explicit game keys keeps fast swings
        # orthogonal without interpolating matrix entries.
        mats=np.stack(mats,axis=1)[rows]
        rots=Rotation.from_matrix(mats.reshape(-1,3,3)).as_quat()[:,[3,0,1,2]].reshape(len(keys),len(names),4).astype('f4')
        ee_frames=[];effectors=[]
        for f,row in zip(frames,rows):
            ee_frames.append(f);effectors.append('RightHand')
            if contact[row]:
                ee_frames.append(f);effectors.append('LeftHand')
        return dict(target_pose_frame_indices=frames,target_pose_bone_names=names,
                    target_pose_positions=points,target_pose_rotations=rots,
                    target_pose_fullbody_flags=np.zeros(len(frames),int),
                    target_effector_frame_indices=ee_frames,target_effector_names=effectors)

def signature(request,targets):
    digest=hashlib.sha256(str(sorted(request.items())).encode())
    for key,value in sorted(targets.items()):
        digest.update(key.encode());digest.update(np.asarray(value).tobytes())
    return digest.hexdigest()

def pending(layout,c,dest):
    job=description(c)
    n=max(30,round(c['ticks']/2)+1)
    request=dict(description=job['prompt'],num_frames=n,frame_rate=30,random_seed=job['seed'],
                 num_variations=3,use_trajectory=False,post_processing=False,diffusion_steps=100,
                 text_encoder_precision='nf4')
    targets=layout.build(c,n)
    digest=signature(request,targets)
    if dest.is_file():
        with np.load(dest) as data:
            if str(data['signature'])==digest and data['points'].shape[:2]==(3,n):
                return
    return request,targets,dest,digest

def save(spec,takes):
    request,targets,dest,digest=spec
    if any(not np.isfinite(s[k]).all() for s in takes for k in ('points','quat')):
        raise ValueError('Non-finite generated motion: '+dest.stem)
    dest.parent.mkdir(parents=True,exist_ok=True)
    temp=dest.with_suffix('.tmp')
    with temp.open('wb') as stream:
        np.savez_compressed(stream,points=np.stack([s['points'] for s in takes]),
                            quat=np.stack([s['quat'] for s in takes]),signature=digest,
                            model='Kimodo-SOMA-RP-v1.1',prompt=request['description'],seed=request['random_seed'],
                            variations=[1,2,3],fps=30,**targets)
    os.replace(temp,dest)

def generate_one(gen,c,destination):
    from kimodo_batch import generate_batch
    spec=pending(WeaponTargets(gen),c,destination)
    if spec:save(spec,generate_batch(gen,[(spec[0],spec[1])])[0])
    print(destination,flush=True)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--engine',type=Path,default=Path('C:/Program Files/Epic Games/UE_5.9'))
    p.add_argument('--project',type=Path,default=Path.home()/'Unreal Projects/MotionLab59')
    p.add_argument('--output',type=Path,default=SAMPLES)
    p.add_argument('--only',nargs='+')
    p.add_argument('--batch-size',type=int,default=6)
    p.add_argument('--pause-file',type=Path,help='Yield the GPU between jobs while this file exists.')
    args=p.parse_args()
    gen=engine_api(args.engine,args.project,'cuda')
    layout=WeaponTargets(gen)
    jobs=armed_performances()
    if args.only:
        unknown=set(args.only)-jobs.keys()
        if unknown:p.error('Unknown performances: '+', '.join(sorted(unknown)))
        jobs={k:jobs[k] for k in args.only}
    order=sorted(jobs.values(),key=lambda c:(c['kind'] not in ('ready','strike','lightstrike'),c['id']))
    from kimodo_batch import generate_batch
    if args.batch_size<1:p.error('batch size must be positive')
    batch=[]
    for i,c in enumerate(order,1):
        spec=pending(layout,c,samples_path(args.output,c['id']))
        if spec:batch.append(spec)
        if not batch or (len(batch)<args.batch_size and i<len(order)):continue
        while args.pause_file and args.pause_file.exists():
            time.sleep(2)
        start=time.monotonic()
        takes=generate_batch(gen,[(s[0],s[1]) for s in batch])
        for spec,group in zip(batch,takes):save(spec,group)
        print(f"ARMED {i}/{len(order)} batch={len(batch)} {batch[-1][2].stem} {time.monotonic()-start:.1f}s",flush=True)
        batch.clear()

if __name__=='__main__':main()
