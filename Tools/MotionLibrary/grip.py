"""Fit articulated hands to the contact surfaces of Mapwar's toy meshes (metres)."""
import numpy as np
from functools import lru_cache
from scipy.spatial.transform import Rotation
from preview_rig import read_prop,read

DIGITS = ('Thumb','Index','Middle','Ring','Little')
# Front support cross section: longitudinal station, bottom, half width.
FORE_END = {'Shotgun':(.183,-.025,.055), 'Rifle':(.176,.002,.039),
            'Gatling':(.074,-.083,.084), 'Bazooka':(.123,-.022,.074),
            'Grenade':(.118,-.103,.090)}

def unit(v):
    return v/np.linalg.norm(v)

def basis(forward, across):
    a=unit(across)
    f=unit(forward-a*np.dot(forward,a))
    return np.column_stack((f,a,np.cross(f,a)))

def aim(source,target):
    a,b=unit(source),unit(target)
    cross=np.cross(a,b)
    if np.linalg.norm(cross)<1e-8:
        return np.eye(3)
    return Rotation.from_rotvec(unit(cross)*np.arctan2(np.linalg.norm(cross),a@b)).as_matrix()

@lru_cache(maxsize=None)
def toy_surface(weapon):
    model,data=read_prop(weapon)
    primitive=model['meshes'][0]['primitives'][0]
    points=read(model,data,primitive['attributes']['POSITION'])
    triangles=points[read(model,data,primitive['indices']).reshape(-1,3)].astype(float)
    normal=np.cross(triangles[:,1]-triangles[:,0],triangles[:,2]-triangles[:,0])
    valid=np.linalg.norm(normal,axis=1)>1e-10
    normal=normal[valid]
    return triangles[valid],normal/np.linalg.norm(normal,axis=1,keepdims=True)

def closest_surface(weapon,p):
    triangles,normals=toy_surface(weapon)
    dot=lambda x,y:np.einsum('ij,ij->i',x,y)
    a,b,c=triangles.transpose(1,0,2)
    plane=p-dot(p-a,normals)[:,None]*normals
    inside=np.ones(len(a),bool)
    points=[]
    for u,v in ((a,b),(b,c),(c,a)):
        edge=v-u
        inside &= dot(np.cross(edge,plane-u),normals)>=-1e-12
        points.append(u+edge*np.clip(dot(p-u,edge)/dot(edge,edge),0,1)[:,None])
    points.append(np.where(inside[:,None],plane,np.inf))
    points=np.array(points)
    row,face=np.unravel_index(np.linalg.norm(points-p,axis=2).argmin(),points.shape[:2])
    return points[row,face],normals[face]

def grip_pose(rest, weapon, side):
    """Return rigid wrist placement and local phalanx rotations in toy space."""
    hand='Hand'+side
    across=rest['Index1'+side]-rest['Little1'+side]
    knuckles=np.mean([rest[d+'1'+side] for d in DIGITS[1:]],axis=0)
    # D points along the palm, N curls the fingers into the toy, A follows the knuckles.
    if weapon=='Spade':
        D,N,A=np.array([1.,0,0]),np.array([0,1.,0]),np.array([0,0,1.])
        row=np.array([.004,-.023,-.060])
        if side=='L':
            D=-D
            row=np.array([-.003,-.017,.092])
        # Opposed contacts on the round shaft let both wrists follow their forearms.
        around=Rotation.from_euler('z',35 if side=='R' else 125,degrees=True).as_matrix()
        D,N,row=around@D,around@N,around@row
        corner=.014
    elif side=='R' or weapon=='MachineGun':
        sign=1 if side=='R' else -1
        A=unit(np.array([0,1.,.32]))
        D=unit(np.array([0,-.32,1.]))
        N=np.array([sign,0,0])
        row=np.array([-.036,-.070,-.022]) if side=='R' else np.array([.036,-.067,.109])
        corner=.026
    else:
        station,bottom,width=FORE_END[weapon]
        D,N,A=np.array([-1.,0,0]),np.array([0,1.,0]),np.array([0,0,1.])
        row=np.array([-width+.016,bottom-.006,station])
        corner=.022
        if weapon in ('Gatling','Bazooka','Grenade'):
            angle=np.deg2rad(-28 if weapon in ('Gatling','Grenade') else 32)
            N=np.array([np.sin(angle),np.cos(angle),0])
            D=np.array([-N[1],N[0],0])
            row=np.array([0,bottom+width,station])-(width+.006)*N
            if weapon in ('Gatling','Grenade'):
                # Support the near lower quadrant of the drum with the fingers
                # running diagonally forward, within reach of the left elbow.
                diagonal=Rotation.from_rotvec(N*np.deg2rad(24)).as_matrix()
                D,A=diagonal@D,diagonal@A
    palm=basis(D,A)@basis(knuckles,across).T
    wrist=row-palm@knuckles
    local={}
    for digit in DIGITS:
        base=wrist+palm@rest[digit+'1'+side]
        prev=palm
        if digit=='Thumb':
            # Oppose the fingers at the rear of the cross section.
            back=row-D*(.046 if weapon!='Spade' else .025)+A*.018
            cornerpoint=back + N*.008
            goals=[cornerpoint,back+N*.035,back+N*.050-A*.013]
        else:
            start=row+A*((base-row)@A)
            edge=start+D*corner
            goals=[edge+N*.003,edge+D*.003+N*.022,edge+N*.049]
        links=[rest[digit+label+side] for label in ('2','3','Tip')]
        lengths=np.linalg.norm(links,axis=1)
        points=[base.copy()]
        for length,target in zip(lengths,goals):
            points.append(points[-1]+length*unit(target-points[-1]))
        surface,normal=closest_surface(weapon,points[-1])
        target=surface+.004*normal
        for _ in range(12):
            points[-1]=target
            for i in (2,1,0):
                points[i]=points[i+1]+lengths[i]*unit(points[i]-points[i+1])
            points[0]=base
            for i in (0,1,2):
                points[i+1]=points[i]+lengths[i]*unit(points[i+1]-points[i])
        for i,link in enumerate(links,1):
            joint=digit+str(i)+side
            world=aim(prev@link,points[i]-points[i-1])@prev
            local[joint]=Rotation.from_matrix(prev.T@world).as_quat()
            prev=world
    return wrist,palm,local
