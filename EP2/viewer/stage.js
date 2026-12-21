function showStage(records, opening){
'use strict';
const $=id=>document.getElementById(id), T=THREE, {catalog}=Atelier;
const shot=new URLSearchParams(location.hash.slice(1)||opening);
let enhanced=!shot.has('classic');
function model(id,team,era){
 return (enhanced&&Northstar.make(id,team,era,mode==='battle'))||Atelier.model(id,team,era)
}
const view=$('view'), renderer=new T.WebGLRenderer({canvas:view,antialias:true,alpha:true});
renderer.setPixelRatio(Math.min(2,devicePixelRatio));
renderer.shadowMap.enabled=true;
renderer.shadowMap.type=T.PCFSoftShadowMap;
renderer.toneMapping=T.ACESFilmicToneMapping;
renderer.toneMappingExposure=1.19;
const scene=new T.Scene(),camera=new T.OrthographicCamera(-1,1,1,-1,.05,350);
const sun=new T.DirectionalLight(0xffedce,2.62),rim=new T.DirectionalLight(0xc6e8ff,1.67);
sun.castShadow=true;sun.shadow.mapSize.set(2048,2048);sun.shadow.bias=-.00032;sun.shadow.normalBias=.012;
rim.position.set(2,4,-6);
scene.add(sun,sun.target,rim,new T.HemisphereLight(0xfff7e9,0x897769,1.72));
const display=new T.Group(),world=new T.Group();
scene.add(display,world);
let side=0,index=6,category=0,age=3,mode='single',yaw=.56,pitch=.36,zoom=1,spin=false,dirty=true;
const center=new T.Vector3(),goal=new T.Vector3(), pi=Math.PI, V=(...a)=>new T.Vector3(...a);
let width=0,height=0,aspect=1,span=5,baseSpan=5,autoFrame=false;
const setOn=(id,b)=>$(id).classList.toggle('on',b);
let state=811;
function rand(){state=(Math.imul(state,1664525)+1013904223)>>>0;return state/4294967296}
function solid(parent,geo,color,x,y,z,roughness=.86,metalness=0){
 const m=new T.Mesh(geo,new T.MeshStandardMaterial({color,roughness,metalness}));
 m.position.set(x,y,z);m.receiveShadow=m.castShadow=true;parent.add(m);return m
}
function scatter(parent,geo,spots,shadows=true){
 const obj=new T.InstancedMesh(geo,new T.MeshStandardMaterial({roughness:1,side:T.DoubleSide}),spots.length);
 const tmp=new T.Object3D();
 spots.forEach(([x,y,z,w,h,d,color,tilt=0,rot=0],i)=>{
  tmp.position.set(x,y,z);tmp.scale.set(w,h,d);tmp.rotation.set(tilt,rot,tilt*.56);tmp.updateMatrix();
  obj.setMatrixAt(i,tmp.matrix);obj.setColorAt(i,new T.Color(color))
 });
 obj.castShadow=shadows;obj.receiveShadow=true;parent.add(obj);return obj
}
function plinth(){
 const g=new T.Group();
 for(const [y,r,h,c] of [[-.32,1.94,.095,0x151b1b],[-.242,1.969,.062,0xad8344],[-.159,1.965,.119,0x39332a],[-.086,1.978,.028,0xe3b765],[-.039,1.942,.082,0x6a6941]])
  solid(g,new T.CylinderGeometry(r,r,h,96),c,0,y,0,.64,.17);
 const tufts=[],gravel=[],soil=[];
 for(let i=0;i<2250;i++){
  let t=rand()*pi*2,r=1.921*Math.sqrt(rand()),x=r*Math.cos(t),z=r*Math.sin(t);
  const h=.009+rand()*.028;
  soil.push([x,.002,z,h*2,.009,h,[0x8c845b,0x63533a,0xa89c71,0x54562e][i%4],0,t]);
  if(r<.68||Math.sin(4*x+z*1.3)+Math.cos(z*5)<-.55)continue;
  if(i%9===0)gravel.push([x,.016,z,h*2.36,h*1.28,h*1.8,i%2?0x756951:0xaaa187,.28,t]);
  if(r>1.12&&i%3===0)for(let j=0;j<6;j++){
   tufts.push([x+rand()*.098,.057,z+rand()*.076,.014,.052+rand()*.148,.012,[0x827d36,0xaaa45b,0x58622a][j%3],rand()-.5,rand()*6])
  }
 }
 scatter(g,new T.IcosahedronGeometry(1,0),soil,false);
 scatter(g,new T.DodecahedronGeometry(1,0),gravel);
 scatter(g,new T.ConeGeometry(1,1,3),tufts,false);
 return g
}
const pedestal=plinth(),tags=[];
const smallBase=new T.CylinderGeometry(.927,.964,.122,40);
const mounts=Array.from({length:11},()=>solid(display,smallBase,0x655a40,0,-.061,0));
function place(id,x,z,size){
 const obj=model(id,side,age);
 obj.scale.setScalar(size/obj.userData.span);obj.position.set(x,0,z);display.add(obj);return obj
}
function sizeCanvas(){
 width=view.clientWidth;height=view.clientHeight;
 if(!width||!height)return;
 aspect=width/height;
 renderer.setSize(width,height,false);
 dirty=true
}
function list(){
 $('list').replaceChildren();
 catalog.forEach((entry,i)=>{
  if(Number(i>=11)!==category)return;
  const b=document.createElement('button');b.innerHTML='<em>'+String(i+1).padStart(2,'0')+'</em>'+entry[1]+'<small>'+entry[2]+'</small>';
  b.classList.toggle('on',i===index&&mode==='single');
  b.onclick=()=>choose(i);$('list').append(b)
 })
}
function choose(i){index=(i+21)%21;category=Number(index>=11);show('single')}
function show(next){
 mode=next;spin=false;playing=false;$('play').textContent='播放';setOn('spin',false);
 const battle=mode==='battle',solo=mode==='single';
 for(const id of ['single','all','battle'])setOn(id,mode===id);
 for(const id of ['tools','note','colors','tray','hint'])$(id).hidden=battle;
 $('info').hidden=!solo;$('status').hidden=$('battlebar').hidden=!battle;
 $('age').hidden=battle;$('surface').hidden=!battle;
 [...$('age').children].forEach((b,i)=>b.classList.toggle('on',i+1===age));
 setOn('units',!category);setOn('houses',!!category);setOn('blue',!side);setOn('red',!!side);
 display.visible=!battle;world.visible=battle;display.clear();$('tags').replaceChildren();tags.length=0;
 zoom=1;dirty=true;list();
 if(battle){initField();focusBattle(true);return}
 if(solo){
  const [,name,era,desc]=catalog[index];
  $('no').textContent='Nº '+String(index+1).padStart(2,'0')+'　/　'+(category?'建筑':'兵种')+'　·　'+(['','黑暗','国王','霸主'][age]+'时代　/　'+era+' 解锁');
  $('title').textContent=name;$('desc').textContent=desc;
  const o=place(index,0,0,category?3.66:3.19);
  display.add(pedestal);yaw=index===6||index===8?.93:.59;pitch=category?.453:.31;
  center.set(0,o.userData.height*o.scale.x*.45,0);
  baseSpan=category?5.95:4.93;
 }else{
  yaw=0;pitch=.59;baseSpan=9.9;center.set(0,.815,0);
  let slot=0;
  for(let i=category?11:0;i<(category?21:11);i++,slot++){
   let n=category?5:6,back=slot<n,l=back?n:5;
   let x=((slot%n)-(l-1)/2)*2.81,z=back?-2.54:2.54;
   let o=place(i,x,z,2.15);o.rotation.y=.49;
   mounts[slot].position.set(x,-.061,z);display.add(mounts[slot]);
   let b=document.createElement('button');b.textContent=catalog[i][1];b.onclick=()=>choose(i);
   $('tags').append(b);tags.push([b,V(x,-.13,z+1.131)])
  }
 }
}
function render(){
 const battle=mode==='battle',mobile=innerWidth<=650;
 renderer.toneMappingExposure=battle?.995:1.19;
 const pad=battle||mobile?0:$('tray').offsetWidth;
 const avail=Math.max(.2,1-pad/width);
 const h=battle?span:Math.max(baseSpan,(mode==='single'?5.06:17.43)/(aspect*avail));
 const s=h/zoom*(mobile&&!battle?1.19:1);
 const dx=pad/width*aspect*s*.5,dy=!battle&&mobile?46/height*s:0;
 Object.assign(camera,{left:-s*aspect/2-dx,right:s*aspect/2-dx,top:s/2-dy,bottom:-s/2-dy});
 camera.updateProjectionMatrix();
 camera.position.set(Math.sin(yaw)*Math.cos(pitch),Math.sin(pitch),Math.cos(yaw)*Math.cos(pitch)).multiplyScalar(108).add(center);
 camera.lookAt(center);camera.updateMatrixWorld();
 const shadow=battle?37:mode==='single'?4.8:12;
 sun.position.set(-.54,.95,.61).multiplyScalar(62).add(battle?V(0,0,0):center);
 sun.target.position.copy(battle?V(0,0,0):center);
 Object.assign(sun.shadow.camera,{near:1,far:160,left:-shadow,right:shadow,top:shadow,bottom:-shadow});
 sun.shadow.camera.updateProjectionMatrix();
 for(const [b,pos] of tags){
  const v=pos.clone().project(camera);
  b.style.left=(v.x+1)*50+'%';b.style.top=(1-v.y)*50+'%';b.hidden=v.x<2*pad/width-1
 }
 renderer.render(scene,camera);dirty=false
}
$('units').onclick=()=>{category=0;index=0;show(mode)};
$('houses').onclick=()=>{category=1;index=11;show(mode)};
$('blue').onclick=()=>{side=0;show(mode)};$('red').onclick=()=>{side=1;show(mode)};
for(const id of ['all','single','battle'])$(id).onclick=()=>show(id);
[...$('age').children].forEach((b,i)=>b.onclick=()=>{age=i+1;show(mode)});
$('prev').onclick=()=>choose(index-1);$('next').onclick=()=>choose(index+1);
$('spin').onclick=()=>{spin=!spin;setOn('spin',spin)};
$('reset').onclick=()=>show(mode);
$('top').onclick=()=>{pitch=pitch>1?.41:1.16;dirty=true};
let drag;
view.onpointerdown=e=>{view.setPointerCapture(e.pointerId);drag=[e.clientX,e.clientY];spin=false;setOn('spin',false)};
view.onlostpointercapture=()=>drag=null;
view.onpointermove=e=>{
 if(!drag)return;
 const x=e.clientX-drag[0],y=e.clientY-drag[1];drag=[e.clientX,e.clientY];
 if(mode==='battle'&&(e.shiftKey||e.buttons===2)){
  const scale=span/height/zoom;
  center.x-=scale*(x*Math.cos(yaw)+y*Math.sin(yaw)/Math.sin(pitch));
  center.z-=scale*(-x*Math.sin(yaw)+y*Math.cos(yaw)/Math.sin(pitch));autoFrame=false
 }else{
  yaw-=x*.009;pitch=Math.max(.075,Math.min(1.53,pitch+y*.008))
 }
 dirty=true
};
view.oncontextmenu=e=>e.preventDefault();
view.onwheel=e=>{e.preventDefault();zoom=Math.max(.49,Math.min(mode==='battle'?8:3.5,zoom*Math.exp(-e.deltaY*.001)));dirty=true};
const ages=['','黑暗','国王','霸主'],techs=['晶脉增产','百战精锐','火药革命'];
const colors=['#7bd5f9','#ff947c','#88e999','#d9a2ff'],factions=['蓝方','红方','绿方','紫方'];
function technology([hp,money,age,count,mask,research,left,upgrade,out]){
 if(out)return '第 '+out+' 回合出局';
 const tags=techs.map((name,i)=>mask&(1<<i)?'<strong>✓'+name+'</strong>':research===i?'<strong>'+name+' '+left+'回合</strong>':'<span>○'+name+'</span>');
 return (upgrade?'升代 '+upgrade+' 回合<br>':'')+tags.join('　')
}
function eventLabel(type,t,f){
 const who=t<0?'':factions[t]+' · ';
 if(type.startsWith('site'))return who+['中央','西部','东部'][+type.slice(4)]+'圣地'+(t<0?'中立':'易主');
 if(type.startsWith('tech'))return who+techs[+type.slice(4)]+'完成';
 return who+({age:'进入'+ages[f.sides[t]?.[2]]+'时代',out:([null,'部队或建筑攻陷基地','圣地天罚摧毁基地','进攻与天罚合力摧毁基地','程序判负'][result.elimination?.[t]]||'基地陷落'),cancel:'研究中断',wrath:'天罚升级'}[type]||type)
}
const map=records.shift(),result=records.pop(),last=result.round;
const points=Array.from(map.tiles,(t,i)=>V(i%50+(i/50|0)%2*.5-24.75,
 t==='W'?-.09:t==='^'?.385:t==='~'?.025:.115,((i/50|0)-24.5)*.8660254));
let playing=false,time=0,built=false,shown=-1;
const army=new Map(),forts=[],control=[],structures=new Map();
if(map.bases.length===4)for(let t=2;t<4;t++)$('focus').add(new Option(factions[t]+'基地',String(t)));
const events=[];
for(const f of records){
 f.byID=new Map(f.units.map(u=>[u[0],u]));
 for(const [type,t] of f.events){
  const holy=type.startsWith('site');
  events.push({r:f.round,name:eventLabel(type,t,f),at:holy?map.anchors[Number(type.slice(4))][0]:t>=0?map.bases[t]:map.anchors[0][0]})
 }
}
const breach=records.find(f=>f.round>0&&f.sides.some((s,t)=>s[0]<records[f.round-1].sides[t][0]));
const loser=records[last].sides.findIndex(s=>s[8]===last);
if(breach)events.push({r:breach.round,name:'基地首次受损',at:map.bases[breach.sides.findIndex((s,t)=>s[0]<records[breach.round-1].sides[t][0])]});
events.push({r:last,name:'终局',at:(map.bases[loser]??map.anchors[0][0])});events.sort((a,b)=>a.r-b.r);
for(const e of events)$('jump').add(new Option('R'+e.r+'　'+e.name,String(e.r)));
$('seek').max=last;
// Subtle soft contact at miniature scale, independent of the directional shadow map.
const contact=(()=>{
 const c=document.createElement('canvas');c.width=c.height=96;
 const ctx=c.getContext('2d'),grad=ctx.createRadialGradient(48,48,0,48,48,48);
 grad.addColorStop(0,'rgba(9,14,8,.59)');grad.addColorStop(.56,'rgba(13,19,11,.25)');
 grad.addColorStop(1,'rgba(16,22,12,0)');ctx.fillStyle=grad;ctx.fillRect(0,0,96,96);
 const m=new T.Mesh(new T.PlaneGeometry(1,1),new T.MeshBasicMaterial({
   map:new T.CanvasTexture(c),transparent:true,depthWrite:false,toneMapped:false}));
 m.rotation.x=-pi/2;
 return (obj,w,d)=>{const pad=m.clone();pad.position.y=.011;pad.scale.set(w,d,1);obj.add(pad)}
})();
const land=new T.Group(),original=new T.Group();
let textured=!shot.has("flat"),painted=false;
function setSurface(){
 if(textured&&!painted){
  FieldSurface.build(land,map,points,scatter);painted=true
 }
 land.visible=textured;original.visible=!textured;dirty=true;
 $('surface').textContent=textured?'地形贴图':'原始色块';
 $('surface').setAttribute('aria-pressed',textured);
 setOn('surface',textured)
}
$('surface').onclick=()=>{textured=!textured;setSurface()};
function initField(){
 if(built)return;
 built=true;state=827;
 const tiles=[],trees=[],trunks=[],rocks=[],ore=[];
 const palette={'.':[0x748151,0x738350,0x798654,0x738151],'^':[0x9d995f],'#':[0x766f5d],'W':[0x387387,0x427f91],'~':[0x617c65],T:[0x516a39],'$':[0x80755c],'*':[0x9c8756]};
 points.forEach(({x,y,z},i)=>{
  let t=map.tiles[i],c=palette[t],h=y+.431;
  tiles.push([x,y-h/2,z,.58,h,.58,c[Math.floor(rand()*c.length)]]);
  if(t==='T')for(let j=-1;j<=1;j++){
   const X=x+.221*j,Z=z+.43*rand()-.215,H=.51+rand()*.52;
   trunks.push([X,y+.111,Z,.044,.29,.044,0x66411d]);
   for(let q=0;q<3;q++)trees.push([X,y+.177+H*(.31+q*.181),Z,.214-q*.03,H*.624,.214-q*.03,[0x203f28,0x325838,0x537342][q]])
  }
  if(t==='#')for(let j=0;j<4;j++)rocks.push([x+rand()*.422-.2,y+.239,z+rand()*.394-.2,.327,rand()*.714+.31,.31,j%2?0x888372:0x666459,.183,rand()*3]);
  if(t==='$'||t==='*')for(let j=0;j<7;j++)ore.push([x+rand()*.542-.27,y+.18,z+rand()*.5-.25,.129,.25+rand()*.54,.129,t==='$'?0x6de1d9:0xf9c35f,rand()-.5,rand()*4]);
 });
 world.add(original,land);
 scatter(original,new T.CylinderGeometry(1,1,1,6),tiles);
 scatter(original,new T.ConeGeometry(1,1,7),trees);
 scatter(original,new T.CylinderGeometry(.71,1,1,5),trunks);
 setSurface();
 scatter(world,new T.DodecahedronGeometry(1,0),rocks);
 scatter(world,new T.OctahedronGeometry(1),ore);
 for(const anchors of map.anchors){
  const c=points[anchors[0]].clone().lerp(points[anchors.at(-1)],.5);
  control.push(Battlefield.sanctuary(world,c,points))
 }
}
const animateBattle=Battlefield.timeline(world,points,map,records);
function battleFrame(){
 const r=Math.floor(time),f=records[r],next=records[Math.min(r+1,last)],k=time-r;
 if(r!==shown){
  for(const [id,obj] of army)if(!f.byID.has(id)){Battlefield.release(obj);world.remove(obj);army.delete(id)}
  for(const [id,t,kind] of f.units){
   const a=f.sides[t][2];if(army.get(id)?.userData.age===a)continue;
   if(army.has(id)){Battlefield.release(army.get(id));world.remove(army.get(id))}
   const obj=model(kind,t,a);obj.userData.age=a;
   Battlefield.rig(obj,kind);
   obj.scale.setScalar(kind===10?.29:kind===7?.31:obj.userData.refined&&kind===6?.384:.417);
   contact(obj,kind===7?3.8:1.57,kind===7?3.35:kind===6||kind===8?2.9:1.42);
   world.add(obj);army.set(id,obj)
  }
  const active=new Set(f.buildings.map(b=>b[2]));
  for(const [p,obj] of structures)if(!active.has(p)){world.remove(obj);structures.delete(p)}
  for(const [t,kind,p,hp,left] of f.buildings){
   const a=f.sides[t][2];
   let obj=structures.get(p);
   if(obj?.userData.age!==a){
    if(obj)world.remove(obj);
    obj=model(kind,t,a);obj.userData.age=a;obj.position.copy(points[p]);
    if(kind===17)contact(obj,5.65,5.35);
    obj.rotation.y=p<1250?0:pi;world.add(obj);structures.set(p,obj)
   }
   const scale=kind===17&&obj.userData.refined?.559:[.591,.291,.285,.28,.567,.48,.245,.546,.314][kind-12];
   obj.scale.set(scale,left?scale*.34:scale,scale)
  }
  for(let t=0;t<f.sides.length;t++){
   const a=f.sides[t][2];
   if(forts[t]?.userData.age!==a){
    if(forts[t])world.remove(forts[t]);
    const obj=model(11,t,a);obj.userData.age=a;obj.position.copy(points[map.bases[t]]);
    obj.rotation.y=map.bases[t]>1250?pi:0;obj.scale.setScalar(.679);world.add(obj);forts[t]=obj
   }
   forts[t].scale.y=f.sides[t][0]===0?.074:.679
  }

  $('score').innerHTML=f.sides.map((s,t)=>'<article style="color:'+colors[t]+'"><b>'+factions[t]+' '+({weak:'弱档',strong:'强档',medium:'强档'}[map.bots[t]]??map.bots[t])+' · '+ages[s[2]]+'时代</b>　'+s[0]+' 血　'+s[3]+' 兵<br><small>'+technology(s)+'</small></article>').join('');
  $('message').textContent=r===last?(result.winner<0?'平局':factions[result.winner]+'获胜')+' · '+({base:'基地陷落',assets:'资产裁决',hp:'基地血差'})[result.reason]:events.find(e=>e.r===r)?.name||'全知视角　·　右键平移　左键旋转　滚轮缩放';
  if(f.activity)$('message').textContent+='　损失（兵击/建筑/天罚） '+f.activity.map((a,i)=>factions[i]+' '+a.slice(0,3).join('/')).join('　');
  $('turn').textContent='R '+r+' / '+last;$('seek').value=r;shown=r
 }
 animateBattle(army,f,next,k,control)
}
function direct(){
 const opt=$('focus').value;
 if(opt==='world'){goal.set(0,0,0);baseSpan=Math.max(52,59/aspect);return}
 let tile;
 if(opt==='auto'){
  const shot=events.filter(e=>e.r<=time+2&&time-e.r<=5).at(-1);
  tile=time<15?map.bases[0]:time>last-14?(map.bases[loser]??map.anchors[0][0]):shot?.at;
  if(tile===undefined){
   const f=records[Math.floor(time)],prev=records[Math.max(0,f.round-1)];
   const hurt=f.units.find(([id,t,k,p,h])=>prev.byID.get(id)?.[4]>h);
   tile=hurt?.[3]??f.units[0]?.[3]??map.anchors[0][0]
  }
 }else tile=opt==='center'?map.anchors[0][0]:map.bases[Number(opt)];
 goal.copy(points[tile]);goal.y+=.71;baseSpan=opt==='auto'?11.2:8.7
}
function focusBattle(reset){
 autoFrame=true;direct();center.copy(goal);span=baseSpan;zoom=1;
 if(reset){yaw=.37;pitch=$('focus').value==='world'?1.31:.73}
 battleFrame();dirty=true
}
function pause(){playing=false;$('play').textContent='播放'}
function seek(r){pause();time=Number(r);focusBattle(false)}
$('play').onclick=()=>{if(playing)return pause();if(time>=last)seek(0);playing=true;$('play').textContent='暂停'};
$('focus').onchange=()=>focusBattle(true);
$('seek').oninput=e=>seek(e.target.value);
$('jump').onchange=e=>{if(e.target.value!==''){$('focus').value='auto';seek(e.target.value);e.target.value=''}};
onkeydown=e=>{
 if(['INPUT','SELECT'].includes(e.target.tagName))return;
 if(mode==='battle'&&e.code==='Space'){e.preventDefault();$('play').click()}
 if(e.key==='ArrowLeft'||e.key==='ArrowRight'){
  const d=e.key==='ArrowLeft'?-1:1;
  if(mode==='battle')seek(Math.max(0,Math.min(last,Math.floor(time)+d)));else choose(index+d)
 }
};
let prev=performance.now();
function tick(now){
 const dt=Math.min(.1,(now-prev)/1000);prev=now;
 if(mode==='battle'&&playing){
  time=Math.min(last,time+dt*Number($('rate').value));battleFrame();
  if(autoFrame){direct();center.lerp(goal,1-Math.exp(-dt*4));span=baseSpan}
  if(time>=last)pause();dirty=true
 }
 if(spin){yaw+=dt*.36;dirty=true}
 if(dirty)render();
 requestAnimationFrame(tick)
}
sizeCanvas();new ResizeObserver(sizeCanvas).observe($('stage'));
function updateVariant(){
 $('variant').textContent=enhanced?'精修版':'原版';
 $('variant').setAttribute('aria-pressed',enhanced);
}
$('variant').onclick=()=>{
 enhanced=!enhanced;updateVariant();
 if(mode==='battle'){
  for(const o of [...army.values(),...structures.values(),...forts])if(o)world.remove(o);
  for(const o of army.values())Battlefield.release(o);
  army.clear();structures.clear();forts.length=0;shown=-1;battleFrame();dirty=true
 }else{
  const old=[yaw,pitch,zoom];show(mode);[yaw,pitch,zoom]=old
 }
};
updateVariant();
if(shot.has('model'))choose(Math.min(20,Math.max(0,Number(shot.get('model'))|0)));
else show(shot.has('battle')?'battle':'single');
if(mode==='battle'&&shot.has('r')){
 seek(Math.max(0,Math.min(last,Number(shot.get('r'))|0)));
 if(shot.has('cell')&&points[+shot.get('cell')]){
  center.copy(points[+shot.get('cell')]);center.y+=.55;autoFrame=false;
  yaw=Number(shot.get('yaw')||0);pitch=Math.max(.1,Math.min(1.5,Number(shot.get('pitch')||.76)));
  span=Math.max(3,Math.min(60,Number(shot.get('span')||11)));
 }
}
if(shot.has('capture')&&mode==='battle'){
 window.arenaFrame=r=>{
  pause();time=Math.min(last,Math.max(0,Number(r)));battleFrame();render();
  return view.toDataURL('image/jpeg',.955)
 }
}
render();$('warning').hidden=true;requestAnimationFrame(tick);
}
