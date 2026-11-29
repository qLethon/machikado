"""Bake compact view arms from the same skinned character, ready pose and toy contacts as gameplay."""
import numpy as np
from scipy.spatial.transform import Rotation
from bake import Baker
from catalog import weapons
from expand import items
from preview_rig import load_model,read_model,read,append,write_glb,DATA

def build_marker(character, *, source=None, destination=None):
    src,data=read_model(source) if source is not None else load_model(character)
    prim=src['meshes'][0]['primitives'][0]
    attr=prim['attributes']
    positions,normals,uv,joints,weights=(read(src,data,attr[a]) for a in ('POSITION','NORMAL','TEXCOORD_0','JOINTS_0','WEIGHTS_0'))
    triangles=read(src,data,prim['indices']).reshape(-1,3)
    skin=src['skins'][0]
    names=[src['nodes'][i]['name'] for i in skin['joints']]
    baker=Baker(src)
    side=[]
    for name in names:
        parent=name
        while parent is not None and parent not in ('ForearmR','ForearmL'):
            parent=baker.parents.get(parent)
        side.append(parent[-1] if parent and name!='Pulse' else '')
    main=joints[:,0]
    arm=np.array(side)[main]
    if character.lower()=='runner':
        legacy=np.isin(main[triangles],[names.index('HandR'),names.index('Pulse')]).all(1)&(np.ptp(uv[triangles],axis=1)<1e-7).all(1)
        triangles=triangles[~legacy]
    slots=[*weapons,'SpadeSupport']
    joints_in_view=len(slots)+1
    doc={'asset':{'version':'2.0'},'scenes':[{'nodes':[0,joints_in_view]}],'scene':0,'nodes':[{'name':'Grip','children':list(range(1,joints_in_view))}],
         'buffers':[{}],'bufferViews':[],'accessors':[],'materials':src['materials'],'textures':src['textures']}
    binary=bytearray()
    view_arms=[];all_pos=[];all_norm=[];all_uv=[];all_slot=[];all_indices=[]
    total=0
    for slot,part in enumerate(slots):
        support=part=='SpadeSupport'
        weapon='Spade' if support else part
        triangles_used=triangles[np.all(arm[triangles]=='R',axis=1) | (np.all(arm[triangles]=='L',axis=1) & (weapon!='Spade'))]
        if support:triangles_used=triangles[np.all(arm[triangles]=='L',axis=1)]
        vertices,index=np.unique(triangles_used,return_inverse=True)
        clip=next(c for c in items if c['id']==weapon+('_Windup' if support else '_Ready'))
        frame=-1 if support else 0
        _,rot,translation,_=baker.bake({**clip,'take':'Kimodo/'+clip['take']+'-0'})
        world={};pose={};rest={}
        for name in names:
            p=baker.parents.get(name)
            parent=world.get(p,np.eye(3))
            local=Rotation.from_quat(rot[name][frame]).as_matrix() if name in rot else np.eye(3)
            world[name]=parent@local
            pose[name]=pose.get(p,np.zeros(3))+parent@translation.get(name,[baker.v[name]])[frame]
            rest[name]=rest.get(p,np.zeros(3))+baker.v[name]
        facing=world['HandR']@Rotation.from_quat(rot['Prop'+weapon][frame]).as_matrix()
        origin=pose['HandR']+world['HandR']@translation['Accessory'][frame]
        bases=np.array([world[n] for n in names])
        offsets=np.array([pose[n]-world[n]@rest[n] for n in names])
        jj=joints[vertices];ww=weights[vertices,:,None];mat=bases[jj]
        xyz=np.sum((np.einsum('vkij,vj->vki',mat,positions[vertices])+offsets[jj])*ww,axis=1)
        normal=np.sum(np.einsum('vkij,vj->vki',mat,normals[vertices])*ww,axis=1)
        view=(xyz-origin)@facing*baker.fit
        normal=normal@facing
        forearm_data=np.zeros((len(vertices),4))
        for s,sign in [('L',1),('R',-1)]:
            # Carry the open elbow end down and out of the first-person frame,
            # leaving the cuff, palm and entire grip in the third-person pose.
            wrist=rest['Hand'+s];shaft=rest['Forearm'+s]-wrist
            along=np.clip(((positions[vertices]-wrist)@shaft/(shaft@shaft)-.40)/.60,0,1)
            elbow=(pose['Forearm'+s]-origin)@facing*baker.fit
            camera_elbow=np.array([sign*.22,-.32,-.42])
            if weapon=='Spade':
                # The camera holds the spade diagonally. Express the sleeve exit
                # in that local frame so the cuff still leads off the screen.
                to_ue=np.array([[0,0,1],[-1,0,0],[0,1,0]])
                view_rotation=Rotation.from_euler('ZYX',[-20,-37,33],degrees=True).as_matrix()
                camera_elbow=to_ue.T@view_rotation.T@to_ue@camera_elbow
            shift=camera_elbow-elbow
            blend=along**2*(3-2*along)*(arm[vertices]==s)
            view+=blend[:,None]*shift
            selected=arm[vertices]==s
            pivot=(pose['Hand'+s]-origin)@facing*baker.fit
            forearm_data[selected,:3]=view[selected]-pivot
            skin_weight=(weights[vertices]*(joints[vertices]==names.index('Forearm'+s))).sum(axis=1)
            forearm_data[selected,3]=sign*skin_weight[selected]*(1-blend[selected])
        view_arms.append(forearm_data)
        all_pos.append(view)
        all_norm.append(normal/np.maximum(np.linalg.norm(normal,axis=1,keepdims=True),1e-8))
        all_uv.append(uv[vertices]);all_slot.extend([slot+1]*len(vertices))
        all_indices.extend(total+index.ravel());total+=len(vertices)
        doc['nodes'].append({'name':'View'+part})
    doc['nodes'].append({'mesh':0,'skin':0})
    jj=np.zeros((total,4),dtype='u1');jj[:,0]=all_slot
    ww=np.zeros((total,4));ww[:,0]=1
    a={'POSITION':append(doc,binary,np.concatenate(all_pos),'VEC3',bounds=True),
       'NORMAL':append(doc,binary,np.concatenate(all_norm),'VEC3'),
       '_MAPWAR_VIEW_ARM':append(doc,binary,np.concatenate(view_arms),'VEC4'),
       'TEXCOORD_0':append(doc,binary,np.concatenate(all_uv),'VEC2'),
       'JOINTS_0':append(doc,binary,jj,'VEC4',5121),'WEIGHTS_0':append(doc,binary,ww,'VEC4')}
    doc['meshes']=[{'primitives':[{'attributes':a,'indices':append(doc,binary,all_indices,'SCALAR',5125),'material':0}]}]
    doc['skins']=[{'skeleton':0,'joints':list(range(joints_in_view)),'inverseBindMatrices':append(doc,binary,np.tile(np.eye(4),(joints_in_view,1,1)),'MAT4')}]
    im=src['images'][0];v=src['bufferViews'][im['bufferView']]
    index=len(doc['bufferViews']);binary.extend(bytes(-len(binary)%4))
    doc['bufferViews'].append(dict(buffer=0,byteOffset=len(binary),byteLength=v['byteLength']))
    offset=v.get('byteOffset',0);binary.extend(data[offset:offset+v['byteLength']])
    doc['images']=[dict(mimeType=im['mimeType'],bufferView=index)]
    suffix='' if character.lower()=='runner' else '-'+character.lower()
    write_glb(doc,binary,destination or DATA/('pulse-marker'+suffix+'.glb'))

if __name__=='__main__':
    for rig in ('Runner','Lumen','Nox'):build_marker(rig)
