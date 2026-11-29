"""Create a self-contained preview rig from the game's GLB, with seven detachable toy meshes."""
from pathlib import Path
import copy,struct,json,subprocess,base64,zlib,os
import numpy as np
from catalog import weapons
HERE=Path(__file__).resolve().parent
DATA=HERE.parents[1]/'Content/District/FPS'
def load_model(rig):
    return read_model(DATA/(rig.lower()+'.glb'))

def read_model(path):
    data=path.read_bytes()
    size=struct.unpack_from('<I',data,12)[0]
    return json.loads(data[20:20+size]),bytearray(data[28+size:])
def write_glb(g,buf,path):
    g['buffers'][0]['byteLength']=len(buf)
    header=json.dumps(g,separators=(',',':')).encode();header+=b' '*(-len(header)%4)
    payload=buf+b'\x00'*(-len(buf)%4)
    path.write_bytes(struct.pack('<4sIIII',b'glTF',2,28+len(header)+len(payload),len(header),0x4e4f534a)+header+struct.pack('<II',len(payload),0x004e4942)+payload)
def read(g,b,ix):
    a=g['accessors'][ix];v=g['bufferViews'][a['bufferView']]
    dt={5126:'<f4',5123:'<u2',5121:'u1',5125:'<u4'}[a['componentType']]
    w={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4,'MAT4':16}[a['type']]
    assert v.get('byteStride',w*np.dtype(dt).itemsize)==w*np.dtype(dt).itemsize
    return np.frombuffer(b,dtype=dt,offset=v.get('byteOffset',0)+a.get('byteOffset',0),count=w*a['count']).reshape(-1,w).copy()
def append(g,b,data,typ,component=5126,bounds=False):
    dt={5126:'<f4',5123:'<u2',5121:'u1',5125:'<u4'}[component]
    a=np.asarray(data,dtype=dt);a=a.reshape(len(a),-1)
    b.extend(b'\x00'*(-len(b)%4));idx=len(g['bufferViews'])
    g['bufferViews'].append(dict(buffer=0,byteOffset=len(b),byteLength=a.nbytes));b.extend(a.tobytes())
    acc=dict(bufferView=idx,componentType=component,count=len(a),type=typ)
    if bounds:acc.update(min=a.min(0).tolist(),max=a.max(0).tolist())
    g['accessors'].append(acc);return len(g['accessors'])-1
def read_prop(name):
    bb=(DATA/('toy-'+name.lower()+'.glb')).read_bytes()
    size=struct.unpack_from('<I',bb,12)[0]
    return json.loads(bb[20:20+size]),bb[28+size:]

def color_image(g,b):
    prop,buf=read_prop('Spade')
    view=prop['bufferViews'][prop['images'][0]['bufferView']]
    data=buf[view['byteOffset']:view['byteOffset']+view['byteLength']]
    b.extend(bytes(-len(b)%4));v=len(g['bufferViews'])
    g['bufferViews'].append(dict(buffer=0,byteOffset=len(b),byteLength=len(data)));b.extend(data)
    i=len(g['images']);g['images'].append(dict(bufferView=v,mimeType='image/png',name='ArmoryEnamel'))
    t=len(g['textures']);g['textures'].append(dict(source=i));m=len(g['materials'])
    g['materials'].append(dict(name='ArmoryEnamel',pbrMetallicRoughness=dict(baseColorTexture=dict(index=t),metallicFactor=0,roughnessFactor=.70),doubleSided=True))
    return m
def standing_scale(g):
    attributes=g['meshes'][0]['primitives'][0]['attributes']
    position=g['accessors'][attributes['POSITION']]
    return 1.55/(position['max'][1]-position['min'][1])
def build(rig):
    g,b=load_model(rig);g.pop('animations',None)
    nodes=g['nodes'];ids={n.get('name'):i for i,n in enumerate(nodes)}
    pars={c:i for i,n in enumerate(nodes) for c in n.get('children',[])}
    hand=ids['HandR'];anchor=np.zeros(3);j=hand
    while j is not None:
        anchor+=nodes[j].get('translation',[0,0,0]);j=pars.get(j)
    mesh=g['meshes'][0];skin=g['skins'][0];skin_j=skin['joints']
    if rig=='Runner':
        prim=mesh['primitives'][0];v=prim['attributes'];ii=read(g,b,prim['indices']).reshape(-1,3)
        uv=read(g,b,v['TEXCOORD_0']);weights=read(g,b,v['JOINTS_0'])[:,0]
        flat=(np.ptp(uv[ii],axis=1)<1e-7).all(1)
        is_hand=np.isin(weights[ii],[skin_j.index(hand),skin_j.index(ids['Pulse'])]).all(1)
        removed=flat&is_hand;assert np.sum(removed)>200
        prim['indices']=append(g,b,ii[~removed].reshape(-1),'SCALAR',5125)
    inverse=read(g,b,skin['inverseBindMatrices']);m=color_image(g,b)
    names=list(weapons)+['Rotor']
    for w in names:
        node=len(nodes); parent=ids['PropGatling'] if w=='Rotor' else hand
        nodes[parent].setdefault('children',[]).append(node);ids['Prop'+w]=node
        nodes.append(dict(name='Prop'+w,translation=[0,0,0]))
        bone=len(skin_j);skin_j.append(node)
        inv=np.eye(4);inv[3,:3]=-anchor;inverse=np.vstack([inverse,inv.reshape(1,16)])
        prop,buf=read_prop('Gatling' if w=='Rotor' else w)
        primitive=prop['meshes'][0]['primitives'][0];attributes=primitive['attributes']
        triangles=read(prop,buf,primitive['indices']).reshape(-1,3)
        which=read(prop,buf,attributes['JOINTS_0'])[:,0]
        triangles=triangles[which[triangles[:,0]]==(1 if w=='Rotor' else 0)]
        keep,faces=np.unique(triangles.flatten(),return_inverse=True)
        verts=read(prop,buf,attributes['POSITION'])[keep]/standing_scale(g)+anchor
        norm=read(prop,buf,attributes['NORMAL'])[keep]
        uv=read(prop,buf,attributes['TEXCOORD_0'])[keep]
        n=len(verts);joint=np.zeros((n,4),dtype=np.uint16);joint[:,0]=bone;weights=np.zeros((n,4));weights[:,0]=1
        attrs=dict(POSITION=append(g,b,verts,'VEC3',bounds=True),NORMAL=append(g,b,norm,'VEC3'),TEXCOORD_0=append(g,b,uv,'VEC2'),JOINTS_0=append(g,b,joint,'VEC4',5123),WEIGHTS_0=append(g,b,weights,'VEC4'))
        mesh['primitives'].append(dict(attributes=attrs,indices=append(g,b,np.array(faces).ravel(),'SCALAR',5123),material=m,mode=4))
    skin['inverseBindMatrices']=append(g,b,inverse,'MAT4')
    return g,b

if __name__=='__main__':
    from pack import RIGS, STUDIO
    folder=STUDIO/'Rigs'
    folder.mkdir(exist_ok=True,parents=True)
    for name in RIGS:
        g,b=build(name)
        write_glb(g,b,folder/(name+'.glb'))
