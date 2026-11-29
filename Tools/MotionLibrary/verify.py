"""Check game bank coverage, distinct choices, contacts and loop endpoints for every rig."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import struct
import numpy as np
from scipy.spatial.transform import Rotation
from scipy.signal import find_peaks
from grip import DIGITS,closest_surface
from bake import Baker
from choices import CHOICES, DEFAULT_CHOICE, RIGS
from pack import DATA, STUDIO, SAMPLES, gltf
from expand import items
from armed_jobs import description,performance,samples_path
from studio_server import Bank

def channels(bank,record):
    names=[];p=0
    while p<len(bank.bones):
        n=bank.bones[p];names.append(bank.bones[p+1:p+1+n].decode());p+=1+n
    p=1+record[0]+5
    while p<len(record):
        joint,kind,frames=struct.unpack_from("<BBH",record,p);p+=4
        width=(4,3,1)[kind];values=np.frombuffer(record,"<f4",frames*width,p).reshape(frames,width)
        p+=4*frames*width
        yield names[joint],kind,values

def check_armed_sources():
    checked=set()
    for c in items:
        if not c.get('weapon'):continue
        action,phase=performance(c)
        assert 0<=phase[0]<phase[1]<=1
        key=action['id']
        if key in checked:continue
        checked.add(key)
        job=description(action)
        with np.load(samples_path(SAMPLES,key)) as src:
            assert str(src['model'])=='Kimodo-SOMA-RP-v1.1'
            assert str(src['prompt'])==job['prompt'] and int(src['seed'])==job['seed']
            points=src['points'];quats=src['quat']
            assert points.shape==(3,quats.shape[1],22,3) and quats.shape[2:]==(22,4)
            assert np.isfinite(points).all() and np.isfinite(quats).all()
            assert list(src['variations'])==[1,2,3] and src['fps']==30
            assert not np.array_equal(points[0],points[1]) and not np.array_equal(points[0],points[2])
            keys=src['target_pose_frame_indices']
            assert keys[0]==0 and keys[-1]==points.shape[1]-1 and np.all(np.diff(keys)>0)
            names=src['target_effector_names'];frames=src['target_effector_frame_indices']
            assert np.array_equal(frames[names=='RightHand'],keys),key
            if action['weapon']!='Spade':assert np.array_equal(frames[names=='LeftHand'],keys),key
            elif action['kind'] in ('strike','airstrike','layer'):assert np.any(names=='LeftHand'),key
            else:assert not np.any(names=='LeftHand'),key
    print(f'{len(checked)} weapon-conditioned performances with 3 distinct takes verified.',flush=True)

def check(studio=STUDIO):
    check_armed_sources()
    count=0;worst=0
    for rig in RIGS:
        base=Bank(DATA/("motion-"+rig.lower()+".bin"))
        seen={k:set() for k in base.records}
        skeleton=Baker(gltf(rig))
        contacts=dict(skeleton.grips)
        wrist,palm,fingers=skeleton.spade_support
        contacts['Spade','L']=(wrist/skeleton.fit,palm,fingers)
        for (weapon,side),(wrist,palm,fingers) in contacts.items():
            for digit in DIGITS:
                tip=wrist+palm@skeleton.v[digit+'1'+side]
                orientation=palm
                for i,label in enumerate(('2','3','Tip'),1):
                    orientation=orientation@Rotation.from_quat(fingers[digit+str(i)+side]).as_matrix()
                    tip+=orientation@skeleton.v[digit+label+side]
                tip*=skeleton.fit
                surface,_=closest_surface(weapon,tip)
                assert np.linalg.norm(tip-surface)<.009,(rig,weapon,side,digit)
        for choice in CHOICES:
            bank=Bank(studio/"Banks"/(rig+"-"+choice+".bin"))
            assert set(bank.records)==set(base.records)=={c["id"] for c in items}
            assert bank.bones==base.bones
            for c in items:
                key=c["id"];record=bank.records[key]
                offset=1+record[0]
                ticks,loop,_=struct.unpack_from("<HBH",record,offset)
                assert ticks==c["ticks"] and bool(loop)==bool(c.get("loop")),key
                seen[key].add(sha256(record).digest())
                if choice==DEFAULT_CHOICE:assert record==base.records[key]
                rot={};root=None;mount=None
                for joint,kind,values in channels(bank,record):
                    assert np.isfinite(values).all()
                    if kind==0:
                        assert np.max(np.abs(np.linalg.norm(values,axis=1)-1))<1e-5
                        rot[joint]=values
                    if kind==1 and joint=='Pelvis':root=values
                    if kind==1 and joint=='Accessory':mount=values
                    if loop:
                        error=min(np.linalg.norm(values[-1]-values[0]),np.linalg.norm(values[-1]+values[0])) if kind==0 else np.linalg.norm(values[-1]-values[0])
                        assert error<1e-5,(rig,choice,key,joint)
                if c.get('weapon'):
                    assert mount is not None
                    for side in ('R',) if c['weapon']=='Spade' else ('R','L'):
                        fingers=skeleton.grips[c['weapon'],side][2]
                        assert all(np.allclose(rot[b],q,atol=1e-5) for b,q in fingers.items())
                if key in ('Spade_Light','Spade_RunF','Spade_SprintLoop'):
                    forearm=skeleton.v['HandR']
                    palm=Rotation.from_quat(rot['HandR']).apply(skeleton.v['Middle1R'])
                    cosine=(palm@forearm)/(np.linalg.norm(palm,axis=1)*np.linalg.norm(forearm))
                    assert cosine.min()>np.cos(np.deg2rad(46)),(rig,choice,key,'carrying wrist')
                spade_swing=c.get('weapon')=='Spade' and c['kind'] in ('wind','swing','recover','strike','airstrike','layer')
                if spade_swing or (c.get("weapon") and c["weapon"]!="Spade"):
                    world={};pos={}
                    for joint in ("Pelvis","Chest","ArmR","ArmL","ForearmR","ForearmL","HandR","HandL"):
                        parent=skeleton.parents.get(joint);basis=world.get(parent,np.eye(3))
                        world[joint]=basis@Rotation.from_quat(rot[joint]).as_matrix()
                        pos[joint]=np.einsum("...ij,j->...i",basis,skeleton.v[joint])+pos.get(parent,root)
                    prop=world["HandR"]@Rotation.from_quat(rot["Accessory"]).as_matrix()
                    origin=pos['HandR']+np.einsum('nij,nj->ni',world['HandR'],mount)
                    if spade_swing:
                        wrist,palm,fingers=skeleton.spade_support
                        wrist=wrist/skeleton.fit
                        frames=len(origin)
                        thumb=rot['Thumb1L'];q=fingers['Thumb1L']
                        error=np.minimum(np.linalg.norm(thumb-q,axis=1),np.linalg.norm(thumb+q,axis=1))
                        closed=np.broadcast_to(error<1e-5,(frames,))
                        assert closed.any(),(rig,choice,key)
                        for finger,q in fingers.items():
                            posed=np.broadcast_to(rot[finger],(frames,4))
                            assert np.min(np.abs(posed[closed]@q))>1.-1e-5,(key,finger)
                        assert np.max(np.abs(world['HandL'][closed]-(prop@palm)[closed]))<.006,(rig,key)
                        lift=(pos['HandR'][-1,1]-pos['ArmR'][-1,1])*skeleton.fit
                        if c['kind']=='wind':
                            assert lift>.20 and prop[-1,1,2]>.58,(rig,choice,key)
                        if c['kind']=='swing':
                            assert lift<-.17 and prop[-1,1,2]<-.66,(rig,choice,key)
                        for side in 'RL':
                            arm=world['Forearm'+side]@skeleton.v['Hand'+side]
                            hand=world['Hand'+side]@skeleton.v['Middle1'+side]
                            cosine=np.sum(arm*hand,axis=1)/(np.linalg.norm(arm,axis=1)*np.linalg.norm(hand,axis=1))
                            assert np.min(cosine[closed])>np.cos(np.deg2rad(80)),(rig,choice,key,side)
                            if choice.startswith('Kimodo'):
                                fore=rot['Forearm'+side]
                                axis=skeleton.v['Hand'+side]/np.linalg.norm(skeleton.v['Hand'+side])
                                twist=2*np.arctan2(fore[:,:3]@axis,fore[:,3])
                                assert np.max(np.abs((twist+np.pi)%(2*np.pi)-np.pi))<np.pi/2,(key,side)
                                for bone in ('Arm','Forearm','Hand'):
                                    poses=Rotation.from_quat(rot[bone+side])
                                    assert (poses[:-1].inv()*poses[1:]).magnitude().max()<np.pi/2,(key,bone,side)
                    else:
                        wrist=skeleton.grips[c['weapon'],'L'][0]
                        closed=slice(None)
                        if choice.startswith('Kimodo'):
                            for side in 'RL':
                                for segment in ('Arm','Forearm','Hand'):
                                    poses=Rotation.from_quat(rot[segment+side])
                                    if len(poses)>1:
                                        step=(poses[:-1].inv()*poses[1:]).magnitude().max()
                                        assert step<np.deg2rad(60),(rig,choice,key,segment,side)
                        if c['kind']=='ready':
                            for side in 'RL':
                                arm=world['Forearm'+side]@skeleton.v['Hand'+side]
                                palm=world['Hand'+side]@skeleton.v['Middle1'+side]
                                cosine=np.sum(arm*palm,axis=1)/(np.linalg.norm(arm,axis=1)*np.linalg.norm(palm,axis=1))
                                assert cosine.min()>np.cos(np.deg2rad(55)),(rig,choice,key,side,'ready wrist')
                    support=origin+np.einsum("nij,j->ni",prop,wrist)
                    worst=max(worst,np.linalg.norm((support-pos["HandL"])[closed],axis=1).max())
                if choice==DEFAULT_CHOICE and key in ('ExploreWalk','ExploreJog'):
                    basis=np.eye(3);hand=0
                    for bone in ('Pelvis','Chest','ArmR','ForearmR','HandR'):
                        hand=hand+np.einsum('...ij,j->...i',basis,skeleton.v[bone])
                        basis=basis@Rotation.from_quat(rot[bone]).as_matrix()
                    cycle=hand[:-1,2]
                    peaks=find_peaks(np.tile(cycle,3),prominence=.015)[0]
                    assert np.sum((peaks>=len(cycle))&(peaks<2*len(cycle)))==1,(rig,key)
                count+=1
        for c in items:
            choices=6 if not c.get('weapon') and (SAMPLES/'HY'/(c['take']+'-0.npz')).is_file() else 3
            assert len(seen[c['id']])==choices,(rig,c['id'])
    assert worst < .001,worst
    print(f"{count} rig/clip/choice records verified. Maximum support-hand error {1000*worst:.4f} mm.")

if __name__=="__main__":check()
