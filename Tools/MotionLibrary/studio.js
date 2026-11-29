import * as T from 'three';
import {GLTFLoader} from 'three/addons/loaders/GLTFLoader.js';
import {OrbitControls} from 'three/addons/controls/OrbitControls.js';
import {clone} from 'three/addons/utils/SkeletonUtils.js';

const el=id=>document.getElementById(id), models=['Kimodo','HY'], modelNames=['Kimodo','HY-Motion 1.0'];
const equipped=['Spade','MachineGun','Shotgun','Rifle','Gatling','Bazooka','Grenade'];
const phases=['JumpTakeoff','JumpRise','JumpApex','JumpFall','Land'];
const text=new TextDecoder(), skeletonCache=new Map(), clipCache=new Map();
let moves=[],selected,section='all',rig='Lumen',slots=['A','A'],picks={},worlds=[],job=0,playing=true,phase=0,duration=1;
let defaultChoice;
let tracked=new T.Vector3();
let renderer,camera,orbit,last=0,side=false,busy=false,loading=false,ready=false;
const canvas=document.querySelector('canvas'), status=s=>el('status').textContent=s;
const fail=e=>status('読み込めませんでした。'+e.message);
async function get(url,json=true){
 const r=await fetch(url);if(!r.ok)throw Error(url+' ('+r.status+')');return json?r.json():r.arrayBuffer();
}
function decode(bytes){
 const d=new DataView(bytes);let p=4;
 const u8=()=>d.getUint8(p++),u16=()=>{const n=d.getUint16(p,true);p+=2;return n;};
 const name=()=>{const n=u8(),s=text.decode(new Uint8Array(bytes,p,n));p+=n;return s;};
 const nb=u8(),count=u16(),bones=Array.from({length:nb},name);
 if(count!==1)throw Error('試写クリップ数');const id=name(),duration=u16()/60,loop=u8(),tracks=[],n=u16();
 for(let j=0;j<n;j++){
  const bone=bones[u8()],kind=u8(),samples=u16(),width=[4,3,1][kind],row=new Float32Array(width*samples);
  for(let k=0;k<row.length;k++){row[k]=d.getFloat32(p,true);p+=4;}
  tracks.push({bone,kind,samples,width,row});
 }
 return {id,duration,loop,tracks};
}
function groupCatalog(catalog){
 const groups=new Map();
 for(const c of catalog){
  const id=c.jumpDir?c.weapon+'_Flight'+c.jumpDir:c.id;
  if(!groups.has(id))groups.set(id,{id,label:c.jumpDir?c.label.split('・')[0]:c.label,group:c.group,rows:[],jump:!!c.jumpDir});
  groups.get(id).rows.push(c);
 }
 return [...groups.values()].sort((a,b)=>Number(b.jump)-Number(a.jump));
}
function active(){return section==='all'?selected.rows:selected.rows.filter(c=>c.stage===section);}
function chosen(row){return picks[rig]?.[row.id]||defaultChoice;}
function singleChoice(rows){const v=chosen(rows[0]);return v&&rows.every(r=>chosen(r)===v)?v:null;}
function nav(){
 const filter=el('filter').value,q=el('search').value.trim().toLowerCase();
 const list=moves.filter(m=>(!filter||m.group===filter)&&(!q||[m.group,m.id,m.label,...m.rows.map(c=>c.label)].join(' ').toLowerCase().includes(q)));
 el('count').textContent=list.length+' 件表示　·　個別指定 '+Object.keys(picks[rig]||{}).length+' / '+moves.reduce((n,m)=>n+m.rows.length,0)+' 区間';
 const fragment=document.createDocumentFragment();
 for(const m of list){
  const b=document.createElement('button');b.textContent=(m.rows.some(row=>picks[rig]?.[row.id])?'✓　':'')+(filter?'':m.group+'　')+m.label;
  b.setAttribute('aria-current',String(m===selected));b.onclick=()=>change(m);fragment.append(b);
 }
 el('moves').replaceChildren(fragment);
}
function change(m){
 selected=m;section='all';el('stage').replaceChildren();el('stage').hidden=!m.jump;
 if(m.jump){el('stage').add(new Option('ジャンプ全体','all'));m.rows.forEach(c=>el('stage').add(new Option(c.label.split('・').at(-1),c.stage)));}
 el('title').textContent=m.label;el('category').textContent=m.group+'　/　'+el('rig').selectedOptions[0].text;
 restoreSlots();phase=0;nav();reload().catch(fail);
}
function explain(){
 const c=active()[0],label=el('rig').selectedOptions[0].text;
 if(selected.jump){
  const hold=c.weapon==='Spade'?'右手に赤えんぴつを持ち、左腕でバランスを取ります。':'両手で玩具を支えたまま、膝を使って着地します。';
  return c.group+'を装備した'+label+'の'+selected.label+'。'+hold+(section==='all'?' 選ぶと5区間をまとめて保存します。':' この区間だけを保存します。');
 }
 if(c.kind==='layer')return c.group+'を装備して'+c.label+'ときの姿勢。ゲームでは発射や振り抜きの腕の動きが重なります。';
 if(c.kind==='jump')return '素手のジャンプ。'+(c.moving?'移動速度を保ったまま跳ぶ場面です。':'その場で踏み切る場面です。');
 if(c.group==='散策')return '散策モードで手を空けているときの動きです。';
 if(c.weapon)return c.group+'を装備した'+label+'の「'+c.label+'」。';
 return label+'の「'+c.label+'」。装備や操作に応じて上半身の動きが重なります。';
}
function modelFor(row,i){return row.kimodoOnly?'Kimodo':models[i];}
function restoreSlots(){const v=singleChoice(active());slots=['A',active()[0].kimodoOnly?'B':'A'];if(v)slots[models.indexOf(v.slice(0,-1))]=v.at(-1);}
function renderCards(){
 const rows=active(),c=rows[0],saved=singleChoice(rows);el('situation').textContent=explain();
 el('cards').replaceChildren();
 models.forEach((_,i)=>{
  const key=modelFor(c,i),label=modelNames[models.indexOf(key)];
  document.querySelectorAll('.tags b')[i].textContent=label;
  const art=document.createElement('article'),title=document.createElement('h3');title.textContent=label;
  const buttons=document.createElement('div');buttons.className='choices';
  for(const v of 'ABC'){
   const b=document.createElement('button');b.textContent=v+' '+['軽やか','弾む','控えめ']['ABC'.indexOf(v)]+(saved===key+v?' ✓':'');b.setAttribute('aria-pressed',String(slots[i]===v));b.disabled=busy;
   b.onclick=()=>{slots[i]=v;reload().catch(fail);};buttons.append(b);
  }
  const variant=key+slots[i],isDefault=variant===defaultChoice,applied=saved===variant;
  const b=document.createElement('button');b.className='save';
  b.textContent=isDefault?(applied?'標準で採用中':'標準に戻す'):(applied?'選択を解除':'ゲーム用に選択');
  b.disabled=busy||loading||(isDefault&&applied);
  b.onclick=()=>save(isDefault||applied?null:variant);buttons.append(b);
  const acting=key==='Kimodo' && c.kimodoActing;
  const prompt=document.createElement('p');prompt.textContent=acting?acting.prompt:c.prompt;prompt.lang='en';
  const info=document.createElement('small');const ix='ABC'.indexOf(slots[i]);
  info.textContent='生成元 '+(acting?acting.id:c.take)+' · seed '+((acting?acting.seed:c.seed)+(key==='HY'?[0,26041,52109][ix]:0))+(key==='Kimodo'?' · variation '+(ix+1):'');
  art.append(title,buttons,prompt,info);
  if(key==='Kimodo' && c.kimodoPosture){
   const source=c.kimodoPosture,pose=document.createElement('p');
   pose.textContent='しゃがみ姿勢 '+source.id+' · seed '+source.seed+'　'+source.prompt;art.append(pose);
  }
  if(acting && acting.id==='SpadeOverhead' && c.kind==='layer'){
   const source=c.kimodoLegs || {id:c.take,seed:c.seed,prompt:c.prompt};
   const legs=document.createElement('p');legs.textContent='移動の生成元 '+source.id+' · seed '+source.seed+'　'+source.prompt;art.append(legs);
  }
  el('cards').append(art);
 });
}
async function save(choice){
 if(busy||loading)return;busy=true;const rows=active(),r=rig;renderCards();
 try{
  const resp=await fetch('/api/choose',{method:'POST',headers:{'Content-Type':'application/json','X-Motion-Studio':'choose'},body:JSON.stringify({rig:r,clips:rows.map(c=>c.id),choice})});
  if(!resp.ok)throw Error('保存エラー '+resp.status);picks[r]=await resp.json();
  status(choice?'保存しました。次回の Mapwar 起動時にこのキャラクターへ反映されます。':'選択を解除しました。ゲームでは標準候補を使います。');
 }catch(e){fail(e);}finally{busy=false;nav();renderCards();}
}
function loadRig(r){
 if(!skeletonCache.has(r))skeletonCache.set(r,new GLTFLoader().loadAsync('/rig/'+r).then(g=>{
  g.scene.traverse(o=>{if(o.isMesh){
   const mat=m=>new T.MeshBasicMaterial({map:m.map,color:m.color,side:T.DoubleSide,alphaTest:m.alphaTest,transparent:m.transparent});
   o.material=Array.isArray(o.material)?o.material.map(mat):mat(o.material);o.frustumCulled=false;
  }});return g.scene;
 }).catch(e=>{skeletonCache.delete(r);throw e;}));
 return skeletonCache.get(r);
}
function makeWorld(base){
 const scene=new T.Scene();scene.background=new T.Color(0xe7ece2);const model=clone(base);scene.add(model);
 const nodes=new Map();model.traverse(o=>{if(o.name)nodes.set(o.name,o);if(o.isMesh)o.frustumCulled=false;});
 const pelvis=nodes.get('Pelvis').position.clone();
 const floor=new T.Mesh(new T.PlaneGeometry(40,40),new T.MeshBasicMaterial({color:0xdfe5d9}));floor.rotation.x=-Math.PI/2;floor.position.y=-.025;scene.add(floor);
 const ring=new T.Mesh(new T.RingGeometry(.62,.63,72),new T.MeshBasicMaterial({color:0xbac5b4}));ring.rotation.x=-Math.PI/2;ring.position.y=-.024;scene.add(ring);
 const grid=new T.GridHelper(26,52,0xc5cdbf,0xd0d8cb);grid.position.y=-.023;scene.add(grid);
 return {scene,model,nodes,pelvis,rig,clips:[]};
}
function disposeWorld(s){
 s.scene.children.filter(o=>o!==s.model).forEach(o=>{o.geometry?.dispose();o.material?.dispose();});
 s.model.traverse(o=>{if(o.isSkinnedMesh)o.skeleton.dispose();});
}
async function fetchClip(r,v,c){
 const key=[r,v,c.id].join('/');
 if(!clipCache.has(key)){
  if(clipCache.size>180)clipCache.delete(clipCache.keys().next().value);
  clipCache.set(key,get('/clip/'+key,false).then(decode).catch(e=>{clipCache.delete(key);throw e;}));
 }
 return clipCache.get(key);
}
async function reload(){
 const id=++job,rows=active(),r=rig;loading=true;renderCards();
 try {
  const [base,...clips]=await Promise.all([loadRig(r),...models.map((_,i)=>Promise.all(rows.map(c=>fetchClip(r,modelFor(c,i)+slots[i],c))))]);
  if(job!==id)return;
  if(worlds[0]?.rig!==r){worlds.forEach(disposeWorld);worlds=models.map(()=>makeWorld(base));}
  worlds.forEach((s,i)=>{s.clips=clips[i];s.nodes.forEach(o=>{if(o.isBone)o.quaternion.identity();});});
  duration=selected.jump&&section==='all'?(2*6.2/18+.24):clips[0][0].duration;
  ready=true;
 }finally{if(job===id){loading=false;renderCards();}}
}
const q0=new T.Quaternion(),q1=new T.Quaternion();
function pose(s,t){
 const rows=active();let ix=0,f=t,flightHeight=0,travel=0;
 if(selected.jump){
  const flight=2*6.2/18,times=[0,.12,(6.2-1)/18,(6.2+1)/18,flight,flight+.24];
  if(section==='all'){while(ix<4&&t>=times[ix+1])ix++;f=t-times[ix];}
  const offset=section==='all'?t:times[phases.indexOf(section)]+t;
  flightHeight=Math.max(0,6.2*offset-9*offset*offset);
  travel=3.5*Math.min(flight+.16,offset);
 }
 const clip=s.clips[ix],c=rows[ix],u=Math.min(1,Math.max(0,f/clip.duration));
 const direction=new T.Vector3(c.dx||0,0,c.dz||0).normalize();
 s.model.position.copy(direction.multiplyScalar(travel));s.model.position.y=flightHeight;
 for(const w of equipped)s.nodes.get('Prop'+w)?.scale.setScalar(w===c.weapon?1:.0001);
 for(const tr of clip.tracks){
  const name=tr.bone==='Accessory'?'Prop'+c.weapon:T.PropertyBinding.sanitizeNodeName(tr.bone);
  const bone=s.nodes.get(name);if(!bone)continue;
  const a=u*(tr.samples-1),i=Math.floor(a),j=Math.min(i+1,tr.samples-1),k=tr.width,alpha=a-i,data=tr.row;
  if(tr.kind===0){
   q0.fromArray(data,i*k);q1.fromArray(data,j*k);const sign=q0.dot(q1)<0?-1:1;
   bone.quaternion.set(q0.x*(1-alpha)+sign*q1.x*alpha,q0.y*(1-alpha)+sign*q1.y*alpha,q0.z*(1-alpha)+sign*q1.z*alpha,q0.w*(1-alpha)+sign*q1.w*alpha).normalize();
  }else if(tr.kind===1){
   for(let z=0;z<3;z++){
    const rest=tr.bone==='Pelvis'?s.pelvis.getComponent(z):0;
    bone.position.setComponent(z,rest+data[i*k+z]*(1-alpha)+data[j*k+z]*alpha);
   }
  }else bone.scale.setScalar(data[i]*(1-alpha)+data[j]*alpha);
 }
}
function draw(now){
 const dt=last?Math.min(.08,(now-last)/1000):0;last=now;
 if(ready&&!loading&&worlds.length){
  if(playing&&!document.hidden)phase=(phase+dt*Number(el('speed').value)/duration)%1;
  const w=canvas.clientWidth,h=canvas.clientHeight;if(canvas.width!==Math.floor(w*renderer.getPixelRatio())||canvas.height!==Math.floor(h*renderer.getPixelRatio()))renderer.setSize(w,h,false);
  const half=Math.floor(w/2);camera.aspect=half/h;camera.updateProjectionMatrix();
  worlds.forEach(s=>pose(s,phase*duration));
  const track=worlds[0].model.position.clone();track.y*=.55;
  const delta=track.clone().sub(tracked);camera.position.add(delta);orbit.target.add(delta);tracked.copy(track);camera.updateMatrixWorld();
  worlds.forEach((s,i)=>{renderer.setViewport(i*half,0,i?w-half:half,h);renderer.setScissor(i*half,0,i?w-half:half,h);renderer.render(s.scene,camera);});
  el('seek').value=String(Math.round(phase*1000));el('clock').textContent=(phase*duration).toFixed(2)+' / '+duration.toFixed(2)+'s';
 }
 requestAnimationFrame(draw);
}
function angle(){orbit.target.set(0,1.04,0).add(tracked);camera.position.set(...(side?[5.4,1.34,.05]:[3.4,1.48,4.2])).add(tracked);orbit.update();el('angle').textContent=side?'正面から見る':'横から見る';}
async function init(){
 const [catalog,saved,info]=await Promise.all([get('/catalog.json'),get('/api/picks'),get('/api/info')]);
 defaultChoice=info.defaultChoice;moves=groupCatalog(catalog);picks=saved;
 const filter=el('filter');filter.add(new Option('すべて',''));for(const g of new Set(moves.map(m=>m.group)))filter.add(new Option(g,g));
 filter.value='マシンガン';filter.onchange=nav;el('search').oninput=nav;
 renderer=new T.WebGLRenderer({canvas,antialias:true});renderer.setPixelRatio(Math.min(devicePixelRatio,1.65));renderer.setScissorTest(true);
 camera=new T.PerspectiveCamera(31,1,.03,70);orbit=new OrbitControls(camera,canvas);orbit.enablePan=false;orbit.minDistance=2;orbit.maxDistance=7;angle();
 el('angle').onclick=()=>{side=!side;angle();};
 el('stage').onchange=()=>{section=el('stage').value;phase=0;restoreSlots();reload().catch(fail);};
 el('rig').onchange=()=>{rig=el('rig').value;change(selected);};
 el('play').onclick=()=>{playing=!playing;el('play').textContent=playing?'一時停止':'再生';};
 el('seek').oninput=()=>{playing=false;el('play').textContent='再生';phase=+el('seek').value/1000;};
 change(moves.find(m=>m.id==='MachineGun_FlightStill'));status('左右は同期再生します。選択はキャラクターごとに保存されます。');requestAnimationFrame(draw);
}
init().catch(fail);
