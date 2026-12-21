// Original EP2 miniatures. Local +Z is forward. One shared material per surface.
const Atelier = (() => {
const T=THREE, pi=Math.PI, tau=2*pi, V=(...v)=>new T.Vector3(...v);
const catalog=[
 ['spear','长枪兵','I','长枪 · 步兵反骑'],['shield','刀盾兵','I','鸢盾 · 正面防线'],['archer','弓箭手','I','长弓 · 远程压制'],
 ['scout','斥候','I','猎鹰 · 林地侦察'],['medic','医师','I','白袍 · 战地救治'],['sapper','工兵','I','破城锤 · 拆除工事'],
 ['knight','骑士','II','重甲战马 · 骑枪冲锋'],['ballista','弩炮','II','双臂重弩 · 穿阵'],['horse_archer','游骑射手','II','轻骑 · 机动射击'],
 ['musketeer','火枪手','III','火药革命 · 火绳枪'],['trebuchet','巨型投石机','III','长臂配重 · 超远攻城'],
 ['base','基地','I','城门与主楼 · 时代核心'],['barracks','兵营','I','操练庭院 · 招募'],['collector','采集场','I','绞盘 · 晶矿开采'],
 ['tower','哨塔','I','木构箭楼 · 警戒'],['beacon','烽火台','I','信号火盆 · 侦察'],['workshop','工坊','I','水轮与熔炉 · 生产'],
 ['castle','城堡','II','环墙与角塔 · 重防御'],['wall','石城墙','II','雉堞 · 连段加固'],['academy','皇家学院','III','穹顶与星仪 · 研究'],
 ['bombard_tower','火炮塔','III','火药革命 · 八角炮垒']
];
const palettes=[['#1853a6','#438da9','#102d57'],['#b02f2d','#df6740','#631e29'],['#218451','#84d871','#124631'],['#7944ab','#c486eb','#402458']];
const oak='#864b28',beam='#573522',bark='#38271e',rope='#d3ad6d',iron='#36404b',steel='#a4b4b9',linen='#f1deae',lime='#d7c59f',stone='#928777',dark='#201f21',skin='#b9784c';
let silverTrim=false,gold,brass,seed=23, team,accent,deep;
function rnd(){seed=(Math.imul(seed,1664525)+1013904223)>>>0;return seed/4294967296}
function surface(key) {
 if(key==='silver')return new T.MeshStandardMaterial({vertexColors:true,side:T.DoubleSide,
  color:0xf1faff,emissive:0xa2caff,emissiveIntensity:.46,metalness:.38,roughness:.235});
 const metal=key==='metal', options={vertexColors:true,roughness:metal?.34:.87,metalness:metal?.54:0,side:T.DoubleSide};
 if(['stone','wood','slate','cloth','grass'].includes(key)){
  const c=document.createElement('canvas'); c.width=c.height=256;
  const a=c.getContext('2d');a.fillStyle='#efefef';a.fillRect(0,0,256,256);
  const grey=(n)=>'rgb('+[n,n,n].join(',')+')';
  if(key==='stone'||key==='slate'){
   const tile=key==='slate',h=tile?16:32,w=tile?32:64;
   a.fillStyle='#898989';a.fillRect(0,0,256,256);
   for(let y=0;y<256;y+=h)for(let x=-(y/h%2)*w/2;x<256;x+=w){
    a.fillStyle=grey(205+Math.floor(rnd()*50));a.fillRect(x+1,y+1,w-2,h-3);
    a.fillStyle='rgba(255,255,255,.6)';a.fillRect(x+1,y+1,w-3,2);
    a.fillStyle='rgba(32,27,20,.26)';a.fillRect(x+1,y+h-4,w-2,2)
   }
  }
  for(let i=0;i<13000;i++){
   a.fillStyle=rnd()<.62?'rgba(48,37,23,.08)':'rgba(255,255,255,.24)';
   a.fillRect(rnd()*256,rnd()*256,key==='wood'?rnd()*62:1+2*rnd(),key==='wood'?.55:1+rnd()*2)
  }
  const tex=new T.CanvasTexture(c);tex.colorSpace=T.SRGBColorSpace;tex.wrapS=tex.wrapT=T.RepeatWrapping;tex.anisotropy=4;
  options.map=tex;options.bumpMap=tex;options.bumpScale=key==='stone'?.035:.014;
 }
 return new T.MeshStandardMaterial(options)
}
const materials={}, templates=new Map();
function group(parent,x=0,y=0,z=0,angle=0){
 const g=new T.Group();g.position.set(x,y,z);g.rotation.y=angle;parent.add(g);return g
}
let joint=0;
function add(g,geo,c,x,y,z,m='plain'){
 if(silverTrim&&(c===gold||c===brass))m='silver';
 const o=new T.Mesh(geo);o.position.set(x,y,z);o.userData={joint,color:new T.Color(c),key:m};g.add(o);return o
}
function box(g,c,x,y,z,w,h,d,m='plain'){return add(g,new T.BoxGeometry(w,h,d),c,x,y,z,m)}
function ball(g,c,x,y,z,w,h,d,m='plain'){
 const o=add(g,new T.SphereGeometry(1,16,12),c,x,y,z,m);o.scale.set(w,h,d);return o
}
function cyl(g,c,x,y,z,r,h,rt=r,m='plain',n=20){return add(g,new T.CylinderGeometry(rt,r,h,n),c,x,y,z,m)}
function ring(g,c,x,y,z,r,t,m='metal'){
 const o=add(g,new T.TorusGeometry(r,t,8,36),c,x,y,z,m);o.rotation.x=pi/2;return o
}
function rod(g,c,a,b,r,rt=r,m='plain',n=10){
 const p=V(...a),v=V(...b).sub(p),mid=p.addScaledVector(v,.5);
 const o=cyl(g,c,...mid.toArray(),r,v.length(),rt,m,n);o.quaternion.setFromUnitVectors(V(0,1,0),v.normalize());return o
}
function line(g,c,pts,r,m='plain'){
 return add(g,new T.TubeGeometry(new T.CatmullRomCurve3(pts.map(p=>V(...p))),18,r,7,false),c,0,0,0,m)
}
function panel(g,c,points,thick,m='plain'){
 const shape=new T.Shape(points.map(p=>new T.Vector2(...p)));
 return add(g,new T.ExtrudeGeometry(shape,{depth:thick,bevelEnabled:false}),c,0,0,0,m)
}
// Bake the static parts once, retaining normals and local UVs. Instances share geometry.
function bake(root){
 root.updateMatrixWorld(true);
 const batches={};
 root.traverse(o=>{
  if(!o.isMesh)return;
  const {key,color}=o.userData, b=batches[key]??={position:[],normal:[],uv:[],color:[],joint:[]};
  const geo=o.geometry;geo.applyMatrix4(o.matrixWorld);
  const {position,normal,uv}=geo.attributes,idx=geo.index;
  for(let i=0;i<(idx?idx.count:position.count);i++){
   const j=idx?idx.getX(i):i;
   b.position.push(position.getX(j),position.getY(j),position.getZ(j));
   b.joint.push(o.userData.joint);
   b.normal.push(normal.getX(j),normal.getY(j),normal.getZ(j));
   b.uv.push(uv.getX(j),uv.getY(j));b.color.push(color.r,color.g,color.b)
  }
  geo.dispose()
 });
 const out=new T.Group();
 for(const [key,b] of Object.entries(batches)){
  const geo=new T.BufferGeometry();
  for(const [name,values] of Object.entries(b))geo.setAttribute(name,new T.Float32BufferAttribute(values,name==='uv'?2:name==='joint'?1:3));
  const mesh=new T.Mesh(geo,materials[key]??=surface(key));mesh.castShadow=mesh.receiveShadow=true;out.add(mesh)
 }
 return out
}
function flag(g,x,y,z,size=1){
 const f=group(g,x,y,z);f.scale.setScalar(size);
 cyl(f,beam,0,.78,0,.027,1.56);ball(f,gold,0,1.59,0,.055,.08,.055,'metal');
 const geo=new T.PlaneGeometry(.86,.49,16,4),p=geo.attributes.position;
 for(let i=0;i<p.count;i++){const u=p.getX(i)+.43;p.setZ(i,.11*Math.sin(8*u)*u);p.setY(i,p.getY(i)-u*.1)}
 add(f,geo,team,.43,1.24,0,'cloth');
 const badge=box(f,gold,.3,1.21,.05,.16,.16,.018,'metal');badge.rotation.z=pi/4;
 rod(f,gold,[.02,1.5,0],[.85,1.41,.046],.012)
}
function shield(g,x,y,z,s=1){
 const f=group(g,x,y,z);f.scale.setScalar(s);
 for(const [color,k,d] of [[gold,1,0],[team,.92,.025],[deep,.76,.045]]){
  const q=panel(f,color,[[-.36,.38],[0,.47],[.36,.38],[.32,-.08],[.19,-.35],[0,-.55],[-.19,-.35],[-.32,-.08]],.04);
  q.scale.set(k,k,1);q.position.z=d
 }
 box(f,gold,0,.015,.095,.056,.72,.02);box(f,gold,0,.11,.096,.5,.057,.02);
 ball(f,steel,0,.07,.12,.079,.08,.045,'metal')
}
function bow(g,x,y,z){
 const f=group(g,x,y,z);
 line(f,oak,[[0,-.71,0],[0,-.48,.15],[0,0,.24],[0,.48,.15],[0,.71,0]],.029,'wood');
 rod(f,linen,[0,-.71,0],[0,.71,0],.007);cyl(f,brass,0,0,.24,.04,.23);
 rod(f,rope,[0,0,-.14],[0,0,.92],.012);rod(f,steel,[0,0,.91],[0,0,1.06],.04,0,'metal')
}
function lance(g,x,y,z,mounted){
 const f=group(g,x,y,z);f.rotation.x=mounted?.78:.13;
 cyl(f,oak,0,.15,0,.032,2.35,.027,'wood');cyl(f,brass,0,1.26,0,.047,.15);
 cyl(f,steel,0,1.53,0,.082,.41,0,'metal',5);
 panel(f,team,[[0,1.23],[-.51,1.19],[-.32,1.08],[-.5,.99],[0,1]],.016,'cloth')
}
function horse(g,heavy){
 const coat=heavy?'#683b28':'#ae7243';
 ball(g,coat,0,.93,0,.316,.36,.78);ball(g,coat,0,.97,-.48,.32,.345,.39);
 for(const k of [-1,1])for(const s of [-1,1]){
  joint=(k<0?1:3)+(s>0?1:0);
  const z=k*.5, x=s*.19, step=s*k*.14;
  rod(g,coat,[x,.99,z],[x,.53,z+step],.134,.079);
  joint+=4;
  ball(g,coat,x,.51,z+step,.087,.092,.085);
  rod(g,coat,[x,.5,z+step],[x,.1,z+step*1.42],.068,.05);
  cyl(g,dark,x,.062,z+step*1.42,.081,.12,.061);
  cyl(g,linen,x,.18,z+step*1.34,.061,.105,.063)
 }
 joint=0;
 rod(g,coat,[0,.89,.41],[0,1.59,.74],.29,.157);
 line(g,bark,[[0,1.19,.26],[0,1.54,.53],[0,1.69,.75]],.089);
 line(g,bark,[[0,1.12,-.72],[.06,.82,-.94],[-.08,.4,-1.04]],.077);
 const head=group(g,0,1.56,.81);head.rotation.x=.58;
 ball(head,coat,0,0,.12,.158,.19,.288);ball(head,bark,0,-.027,.36,.115,.108,.132);
 for(const s of [-1,1]){
  cyl(head,coat,s*.09,.216,-.03,.051,.19,.007);
  ball(head,dark,s*.146,.03,.13,.028,.031,.03);
  line(g,beam,[[s*.13,1.39,1.09],[s*.25,1.26,.6],[s*.27,1.58,.27]],.016);
  box(g,team,s*.304,.99,-.19,.058,.61,.82,'cloth');
  box(g,gold,s*.343,.73,-.19,.02,.041,.84);
  if(heavy)for(let j=0;j<4;j++) box(g,steel,s*.314,.89+j*.069,.4,.047,.085,.32,'metal');
 }
 for(let z of [.02,.31])rod(head,beam,[0,0,z],[0,0,z+.035],z?.135:.195);
 if(heavy)ball(head,steel,0,.141,.13,.126,.08,.22,'metal');
 ball(g,beam,0,1.25,-.13,.36,.123,.392,'wood')
}
function soldier(g,id){
 const mounted=['knight','horse_archer'].includes(id), armored=['spear','shield','knight','musketeer'].includes(id);
 if(mounted)horse(g,id==='knight');
 const u=group(g,0,mounted?.52:0,mounted?-.09:0);
 const robe=id==='medic'?linen:team;
 for(const s of [-1,1]){
  const hip=[s*.13,.84,0],knee=[s*(mounted?.37:.16),mounted?.58:.46,mounted?.19:s*.105],foot=[knee[0],mounted?.23:.105,mounted?-.01:s*.135];
  joint=mounted?0:s<0?1:2;
  rod(u,deep,hip,knee,.126,.096,'cloth');
  if(!mounted)joint+=4;
  rod(u,beam,knee,foot,.09,.068,'wood');
  ball(u,bark,...foot,.084,.079,.149);ball(u,armored?steel:oak,...knee,.095,.098,.102,'metal');
  if(!mounted)cyl(u,brass,foot[0],.255,foot[2],.082,.037)
 }
 joint=0;
 cyl(u,robe,0,.79,0,.296,id==='medic'?.62:.36,.19,'cloth');
 cyl(u,armored?iron:robe,0,1.14,0,.202,.46,.27,armored?'metal':'cloth');
 ball(u,robe,0,1.17,.068,.211,.263,.218,'cloth');
 cyl(u,beam,0,.978,0,.25,.096,.246,'wood');box(u,gold,0,.98,.252,.113,.074,.035,'metal');
 for(const s of [-1,1])rod(u,rope,[s*.185,1.37,.16],[s*.11,1.021,.241],.025);
 const cape=panel(u,deep,[[-.2,1.39],[.2,1.39],[.32,.62],[0,.53],[-.32,.62]],.045,'cloth');
 cape.rotation.x=.27;cape.position.z=-.575;
 cyl(u,team,0,1.396,0,.246,.11,.21,'cloth');
 ball(u,skin,0,1.578,.026,.156,.202,.165);
 ball(u,skin,0,1.56,.18,.033,.043,.041);
 ball(u,bark,0,1.487,.111,.128,.099,.092);
 for(const s of [-1,1])ball(u,dark,s*.067,1.602,.173,.02,.011,.011);
 const helmet=armored?steel:id==='medic'?linen:deep;
 ball(u,helmet,0,1.698,0,.197,.183,.205,armored?'metal':'cloth');
 cyl(u,armored?gold:team,0,1.675,0,id==='musketeer'?.306:.209,.043,.205);
 if(armored){
  box(u,steel,0,1.602,.207,.035,.14,.031,'metal');
  for(const s of [-1,1])box(u,iron,s*.145,1.555,.09,.053,.185,.131,'metal');
  if(id==='knight'||id==='shield'){
   ball(u,steel,0,1.53,.155,.15,.103,.092,'metal');
   for(let j=-2;j<=2;j++)box(u,dark,j*.037,1.524,.247-Math.abs(j)*.007,.012,.065,.01)
  }
 }else ball(u,helmet,0,1.61,-.093,.198,.215,.19,'cloth');
 if(id==='knight'){
  cyl(u,brass,0,1.861,0,.061,.118,.048,'metal');
  // A swept white plume with tapered vanes, distinct from the house-colour fabric.
  for(let j=-2;j<=2;j++){
   const path=new T.CatmullRomCurve3([V(0,1.89,0),V(.025*j,2.092,-.068),
    V(.042*j,2.18-.021*Math.abs(j),-.262),V(.058*j,2.026-.052*Math.abs(j),-.558+.022*Math.abs(j))]);
   const pts=path.getPoints(12);
   for(let k=0;k<12;k++){
    const width=t=>.004+.048*Math.sin(Math.PI*t/12);
    rod(u,j%2?'#e7eff5':'#ffffff',pts[k].toArray(),pts[k+1].toArray(),width(k),width(k+1),'plain',8)
   }
  }
 }else if(['musketeer','scout'].includes(id))
  line(u,accent,[[0,1.835,0],[.025,2.03,-.132],[.061,1.957,-.32],[.079,1.83,-.46]],.055);
 for(const s of [-1,1]){
  joint=s<0?9:10;
  const shoulder=[s*.267,1.314,0],elbow=[s*.37,1.07,.083],hand=[s*.355,1.119,.36];
  rod(u,robe,shoulder,elbow,.105,.087,'cloth');rod(u,beam,elbow,hand,.089,.061);
  ball(u,armored?steel:robe,...shoulder,.145,.115,.154,armored?'metal':'cloth');
  ball(u,oak,...hand,.076,.079,.081);
  if(armored)cyl(u,brass,s*.274,1.287,0,.145,.038,.145,'metal')
 }
 joint=9;
 if(id==='spear'||id==='knight')lance(u,-.35,1.12,.363,mounted);
 joint=10;
 if(['spear','shield','knight'].includes(id))shield(u,.31,1.13,.415,id==='shield'?1.26:.76);
 if(id==='shield'){
  joint=9;
  cyl(u,steel,-.355,1.62,.36,.056,.85,.01,'metal',5);
  box(u,gold,-.355,1.21,.36,.327,.047,.064)
 }
 if(['archer','horse_archer'].includes(id)){
  bow(u,.355,1.11,.118);joint=0;cyl(u,oak,-.213,1.26,-.26,.104,.6,.114,'wood');
  for(let i=0;i<6;i++)cyl(u,linen,-.27+(i%3)*.059,1.621+i*.012,-.297+.067*(i%2),.013,.27)
 }
 if(id==='medic'){
  joint=9;
  cyl(u,oak,-.355,1.07,.36,.032,2.14);ring(u,gold,-.355,2.18,.36,.14,.035).rotation.x=0;
  ball(u,accent,-.355,2.18,.36,.073,.106,.073);joint=10;box(u,oak,.33,1.03,.36,.28,.272,.167);
  box(u,linen,.33,1.03,.45,.18,.045,.025);box(u,linen,.33,1.03,.45,.046,.19,.025)
 }
 if(id==='scout'){
  joint=10;
  const bird=group(u,.365,1.24,.36);ball(bird,oak,0,.097,0,.098,.162,.13);
  ball(bird,linen,0,.251,.044,.077,.084,.081);rod(bird,gold,[0,.241,.09],[0,.214,.212],.045,.003);
  for(let s of [-1,1])rod(bird,bark,[s*.05,.16,0],[s*.5,.405,-.097],.093,.012);
  joint=0;
  box(u,beam,-.31,.895,.09,.17,.231,.22)
 }
 if(id==='sapper'){
  joint=9;
  cyl(u,oak,-.35,.982,.36,.041,1.467,.042,'wood');
  box(u,iron,-.35,1.663,.36,.536,.204,.21,'metal');
  for(const s of [-1,1])box(u,steel,-.35+s*.229,1.663,.36,.072,.236,.239,'metal');
  joint=0;
  box(u,beam,0,1.183,-.31,.52,.61,.313,'wood')
 }
 if(id==='musketeer'){
  joint=9;
  rod(u,oak,[-.42,.947,.19],[.38,1.173,.44],.091,.05,'wood');
  rod(u,iron,[-.19,1.095,.29],[1.012,1.371,.634],.04,.048,'metal');
  for(let i=0;i<3;i++)ball(u,brass,-.19+i*.13,1.133+i*.03,.283+i*.04,.042,.06,.045,'metal')
 }
}
function wheel(g,x,y,z,r){
 joint=z<0?1:2;
 const w=group(g,x,y,z);w.rotation.z=pi/2;
 ring(w,oak,0,0,0,r,.074,'wood');ring(w,iron,0,0,0,r+.047,.036);
 cyl(w,brass,0,0,0,.104,.28);
 for(let i=0;i<6;i++)rod(w,oak,[0,0,0],[r*Math.cos(i*pi/3),0,r*Math.sin(i*pi/3)],.039)
}
function engine(g,treb){
 for(const s of [-1,1]){
  box(g,oak,.46*s,.48,0,.19,.21,2.18,'wood');
  box(g,beam,0,.405,.72*s,1.52,.156,.154,'wood');
  for(const k of [-1,1])wheel(g,.657*s,.379,.735*k,.312);
  joint=0;
  box(g,team,.461*s,.506,.973,.221,.239,.199);
 }
 if(!treb){
  box(g,beam,0,.829,0,.596,.47,.59,'wood');box(g,oak,0,1.127,0,.275,.219,2.472,'wood');
  for(const s of [-1,1]){
   cyl(g,rope,s*.481,1.118,.677,.141,.776,.141,'wood');
   for(let j=0;j<6;j++)ring(g,brass,s*.481,.811+j*.119,.677,.141,.021);
   line(g,oak,[[.42*s,1.151,.676],[1.01*s,1.151,.564],[1.482*s,1.151,.194]],.078,'wood');
   rod(g,linen,[1.482*s,1.18,.194],[0,1.264,-.847],.017);
   box(g,iron,0,1.118+.35*s,.68,1.35,.099,.411,'metal')
  }
  rod(g,rope,[0,1.29,-.87],[0,1.29,1.47],.041);
  rod(g,steel,[0,1.29,1.47],[0,1.29,1.847],.126,0,'metal',5)
 }else{
  for(let s of [-1,1]){
   for(let k of [-1,1])rod(g,oak,[s*.454,.552,k*.91],[s*.454,2.666,0],.112,.089,'wood',4);
   box(g,beam,s*.454,1.35,0,.19,.169,1.312,'wood');
   box(g,team,s*.454,2.377,0,.218,.23,.421)
  }
  rod(g,iron,[-.686,2.6,0],[.686,2.6,0],.103);
  joint=9;
  rod(g,oak,[0,2.104,.739],[0,4.316,-2.56],.153,.055,'wood',6);
  box(g,beam,0,1.684,.739,.661,.711,.616,'wood');
  for(let k of [-1,1])box(g,iron,0,1.684,.739+k*.223,.713,.756,.066,'metal');
  for(let k of [-1,1])rod(g,rope,[0,4.316,-2.56],[k*.131,3.496,-2.71],.021);
  ball(g,stone,0,3.441,-2.71,.218,.218,.218)
 }
}
function door(g,x,y,z,s){
 const f=group(g,x,y,z);f.scale.setScalar(s);
 for(const [r,c,d] of [[.44,lime,0],[.341,bark,.057]]){
  const pts=[[-r,0],[r,0]];
  for(let i=0;i<=14;i++)pts.push([r*Math.cos(i*pi/14),.761+r*Math.sin(i*pi/14)]);
  panel(f,c,pts,.091,'stone').position.z=d
 }
 for(let j=-3;j<=3;j++)box(f,oak,j*.091,.459,.161,.076,.895,.039,'wood');
 for(const h of [.25,.71])box(f,iron,0,h,.191,.639,.05,.037);
 ring(f,gold,0,.507,.213,.066,.015).rotation.x=0
}
function hall(g,x,z,w,d,h,wood=false){
 const f=group(g,x,0,z);
 for(const k of [-1,1])box(f,gold,0,h-.143,k*(d/2+.088),w+.244,.057,.048,'metal');
 box(f,stone,0,.14,0,w+.163,.28,d+.163,'stone');
 box(f,wood?lime:'#cebd9d',0,h/2+.13,0,w,h-.13,d,wood?'cloth':'stone');
 for(const s of [-1,1]){
  for(const k of [-1,1])box(f,beam,s*w/2,h/2,k*d/2,.117,h,.121,'wood');
  for(let j=0;j<3;j++){
   const px=(j-1)*w*.327;
   box(f,beam,px,h*.57,s*d/2,.077,h*.834,.107,'wood');
   if(j!==1||s===-1){
    box(f,dark,px,h*.617,s*(d/2+.061),.214,.393,.042);
    box(f,rope,px,h*.62,s*(d/2+.089),.028,.387,.024);
    box(f,oak,px,h*.413,s*(d/2+.089),.283,.072,.099)
   }
   box(f,oak,s*w/2,h*.57,(j-1)*d*.32,.093,h*.826,.077,'wood')
  }
  box(f,beam,0,h-.05,s*d/2,w+.243,.14,.178,'wood');
  const slope=d*.461,run=d*.5+.21;
  const roof=box(f,team,0,h+slope/2,s*run/2,w+.362,.123,Math.hypot(slope,run),'slate');
  roof.rotation.x=s*Math.atan2(slope,run);
  const tri=panel(f,oak,[[-d/2,0],[d/2,0],[0,slope]],.043,'wood');
  tri.rotation.y=pi/2;tri.position.set(s*w/2,h,0)
 }
 box(f,brass,0,h+d*.461,0,w+.43,.121,.119,'metal');
 door(f,0,.041,d/2+.034,.837)
}
function turret(g,x,z,r,h,roof=true,wood=false){
 const f=group(g,x,0,z);
 cyl(f,wood?oak:stone,0,h/2,0,r*1.084,h,r,wood?'wood':'stone',12);
 for(let y of [.127,h*.58,h-.14])cyl(f,wood?beam:lime,0,y,0,r*1.104,.118,r*1.092,'stone',12);
 cyl(f,wood?beam:lime,0,h,0,r*1.12,.261,r*1.22,'stone',12);
 for(let j=0;j<12;j++){
  const p=group(f,0,0,0,j*pi/6);
  if(j%2===0)box(p,dark,0,h*.77,r,.076,.285,.042);
  if(!roof)box(p,stone,0,h+.245,r*1.09,r*.353,.301,r*.244,'stone')
 }
 ring(f,gold,0,h-.065,0,r*1.183,.039);
 if(roof){
  cyl(f,team,0,h+r*.942,0,r*1.39,r*1.826,.057,'slate',12);
  cyl(f,deep,0,h+.112,0,r*1.42,.104,r*1.322,'slate',12);
  ball(f,gold,0,h+r*1.87,0,.071,.111,.071,'metal')
 }
}
function curtain(g,x,z,w,h){
 const f=group(g,x,0,z);
 box(f,stone,0,h/2,0,w,h,.522,'stone');
 box(f,gold,0,h-.086,0,w+.056,.061,.591,'metal');
 box(f,lime,0,h,0,w+.043,.119,.638,'stone');
 box(f,'#766b5c',0,.156,0,w+.076,.312,.689,'stone');
 let n=Math.ceil(w/.447);
 for(let i=0;i<n;i++)box(f,lime,(i+.5)*w/n-w/2,h+.18,0,w/n*.59,.317,.511,'stone');
 for(let s of [-1,1]){
  box(f,team,s*w*.318,h*.75,.286,.264,.584,.063,'cloth');
  box(f,gold,s*w*.318,h*.75,.327,.12,.12,.034).rotation.z=pi/4
 }
}
function crate(g,x,z,s){
 const a=group(g,x,s/2,z);a.scale.setScalar(s);
 box(a,oak,0,0,0,1,1,1,'wood');
 for(let k of [-1,1])box(a,beam,k*.39,0,0,.09,1.043,1.063);
 box(a,rope,0,0,.532,1.232,.106,.048).rotation.z=.78
}
function fortress(g,age,castle){
 if(age===1){
  hall(g,0,-.27,2.14,1.58,1.43,true);
  for(let s of [-1,1])for(let j=0;j<9;j++)cyl(g,oak,s*1.26,.425,j*.249-1.14,.123,.861,.092,'wood',7);
  flag(g,-.627,2.121,-.27,.85);crate(g,.771,.939,.409);return
 }
 const grand=castle||age===3, w=castle?3.94:3.36;
 box(g,stone,0,.074,0,w,.148,2.942,'stone');
 hall(g,0,-.458,2.201,1.67,grand?2.577:1.983);
 for(let s of [-1,1]){
  const wall=group(g,s*w*.455,0,0,pi/2);curtain(wall,0,0,2.568,1.162);
  for(let k of [-1,1])turret(g,s*w*.452,k*1.23,castle?.495:.387,(k===1?1.68:2.189)+(grand?.419:0),grand||k<0);
 }
 curtain(g,0,1.232,w*.841,1.191);
 box(g,stone,0,.843,1.281,1.091,1.681,.689,'stone');door(g,0,0,1.617,1.172);
 if(grand){
  turret(g,0,-.611,.544,3.541,true);
  for(let k of [-1,1])flag(g,w*.452*k,2.91,1.23,.674);
  cyl(g,team,0,1.923,1.281,.863,.611,.284,'slate',4).rotation.y=pi/4
 }
 flag(g,0,grand?4.593:2.752,-.587,.886)
}
function building(g,id,age){
 if(id==='base'||id==='castle')fortress(g,age,id==='castle');
 if(id==='barracks'){
  hall(g,0,-.414,2.85,1.383,1.276,true);
  for(let s of [-1,1]){
   const f=group(g,s*1.088,0,.769,.215*s);
   box(f,beam,0,.478,0,.931,.125,.127,'wood');
   for(let j=-1;j<=1;j++)cyl(f,oak,j*.292,.609,0,.051,1.218,.036,'wood');
   shield(f,0,.665,.084,.83);lance(f,.417,.813,0,false);f.scale.setScalar(.79)
  }
  flag(g,-.964,1.911,-.411,.771)
 }
 if(id==='collector'){
  hall(g,-.63,-.38,1.271,1.13,1.019,true);
  for(let x of [.356,1.064])for(let k of [-1,1])
   rod(g,oak,[x,0,k*.681],[x,1.864,0],.079,.068,'wood');
  rod(g,beam,[.201,1.688,0],[1.317,1.688,0],.093);wheel(g,1.274,1.688,0,.47);
  cyl(g,rope,.699,1.189,0,.026,.961);cyl(g,oak,.699,.619,0,.197,.389,.264,'wood');
  for(let i=0;i<11;i++)cyl(g,i%2?'#4d9aaa':'#82d1d4',rnd()*1.51-.92,.213,.623+rnd()*.315,.119,.326+rnd()*.591,0,'metal',5).rotation.z=rnd()-.5
 }
 if(id==='tower'){
  for(let s of [-1,1]){
   for(let k of [-1,1])rod(g,oak,[s*.571,0,k*.571],[s*.424,2.568,k*.424],.086,.073,'wood');
   for(let k of [-1,1])rod(g,beam,[s*.506,.366,k*.506],[-s*.431,1.947,k*.431],.051);
   box(g,oak,0,2.24,0,1.4,.408,1.4,'wood')
  }
  cyl(g,team,0,3.197,0,1.233,.868,.042,'slate',4).rotation.y=pi/4;
  for(let s of [-1,1])for(let k of [-1,1])box(g,beam,s*.58,2.62,k*.58,.093,.596,.093);
  box(g,gold,0,2.398,0,1.43,.067,1.43,'metal');flag(g,0,3.64,0,.671);shield(g,0,2.23,.747,.591)
 }
 if(id==='beacon'){
  turret(g,0,0,.57,1.951,false);
  cyl(g,iron,0,2.369,0,.411,.618,.763,'metal');
  ring(g,gold,0,2.668,0,.74,.058);
  for(let j=0;j<25;j++){
   const r=rnd()*.477,t=j*2.4,h=.674+rnd()*(1.08-r);
   cyl(g,j%2?'#fa7320':'#ffd063',r*Math.cos(t),2.532+h/2,r*Math.sin(t),.193,h,0,'plain',7).rotation.z=.26*rnd()
  }
  shield(g,0,1.377,.59,.729)
 }
 if(id==='workshop'){
  hall(g,0,-.154,2.426,1.893,1.332,true);
  for(const s of [-1,1]){
   const h=s<0?2.84:2.364;
   box(g,stone,s*.803,h/2,-.739,.421,h,.416,'stone');box(g,bark,s*.803,h,-.739,.507,.216,.511)
  }
  const w=group(g,1.426,.881,.241);w.scale.setScalar(1.82);wheel(w,0,0,0,.406);
  for(let j=0;j<12;j++){const p=group(w);p.rotation.x=j*pi/6;box(p,oak,0,.434,0,.207,.08,.114,'wood')}
  crate(g,-.963,1.113,.511);crate(g,-.431,1.143,.383)
 }
 if(id==='wall'){
  curtain(g,0,0,3.622,1.429);for(let s of [-1,1])turret(g,1.64*s,0,.487,1.693,false)
 }
 if(id==='academy'){
  for(let s of [-1,1])hall(g,s*1.026,-.224,1.326,1.453,1.469);
  turret(g,0,.096,.837,1.993,true);ball(g,'#427b7b',0,2.163,.096,.984,1.013,.984,'metal');
  ring(g,gold,0,2.246,.096,.988,.051);door(g,0,0,.966,1.106);
  for(let i=0;i<3;i++){const r=ring(g,gold,0,3.759,.098,.459,.029);r.rotation.set(i*.88,.4,i*.73)}
  ball(g,gold,0,3.749,.098,.149,.149,.149,'metal');cyl(g,gold,0,3.554,.098,.036,.891)
 }
 if(id==='bombard_tower'){
  turret(g,0,0,1.086,2.132,false);door(g,0,0,1.13,.95);
  cyl(g,team,0,1.56,0,1.139,.164,1.136,'cloth',12);
  const c=group(g,0,2.684,.149,.471);c.rotation.x=-.204;
  box(c,oak,0,-.187,0,.87,.41,1.134,'wood');
  rod(c,brass,[0,0,-.67],[0,0,1.629],.383,.227,'metal',24);
  for(let z of [-.571,-.243,.514,1.546])rod(c,gold,[0,0,z],[0,0,z+.091],.402-z*.061,.402-z*.061,'metal');
  rod(c,dark,[0,0,1.638],[0,0,1.651],.193);
  flag(g,-.546,2.212,-.644,.882)
 }
}
function model(index,side=0,age=3){
 const key=[index,side,age].join('/');
 if(!templates.has(key)){
  joint=0;
  silverTrim=index===6||index===7||index===8;
  gold=silverTrim?'#f8fcff':['','#744728','#e0ecff','#ffbe33'][age];
  brass=silverTrim?'#b6ccdf':['','#633923','#abbfcc','#d89936'][age];
  seed=519+index;[team,accent,deep]=palettes[side];
  const root=new T.Group(),id=catalog[index][0];
  if(index>=11)building(root,id,age);
  else if(index===7||index===10)engine(root,index===10);
  else soldier(root,id);
  joint=0;
  // Bind trim to the owner's current age, independently of the unlock tier.
  if(index<11 && index!==7 && index!==10){
   const body=root.children.at(-1);
   for(const [y,r] of [[.981,.252],[1.375,.254],[.644,.288]])
    ring(body,gold,0,y,0,r,.016);
   for(const sign of [-1,1]){
    joint=sign<0?9:10;
    ring(body,gold,sign*.267,1.297,0,.144,.018);
    rod(body,gold,[sign*.367,1.098,.231],[sign*.363,1.104,.274],.083,.082,'metal')
   }
  }
  if(index===8){
   const rider=root.children.at(-1);
   joint=0;
   ring(rider,gold,0,1.672,0,.207,.022);
   joint=10;
   for(let h of [-.54,.54])cyl(rider,gold,.355,1.11+h,.239,.04,.062,.038,'metal');
  }
  if(index===7||index===10)for(const s of [-1,1]){
   box(root,gold,.46*s,.581,0,.205,.034,2.18,'metal');
   for(const k of [-1,1])ring(root,gold,.72*s,.379,.735*k,.305,.029).rotation.z=pi/2
  }
  const obj=bake(root),bounds=new T.Box3().setFromObject(obj);
  obj.userData={height:bounds.max.y,span:Math.max(...bounds.getSize(V()).toArray())};
  templates.set(key,obj)
 }
 return templates.get(key).clone()
}
return {model,catalog,palettes}
})();
