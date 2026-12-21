// All motion is a function of replay time. Seeking never depends on the preceding render.
const Battlefield=(()=>{
 const T=THREE,pi=Math.PI,tau=2*pi,colors=[0x187bff,0xf1351e,0x16ba57,0xa33aff],gold=0xf5bd4a;
 const clamp=x=>Math.min(1,Math.max(0,x)),ease=x=>clamp(x)**2*(3-2*clamp(x));
 const V=(...p)=>new T.Vector3(...p);
 function sanctuary(parent,center,points){
  const base=new T.Group(),hall=new T.Group();
  base.position.copy(center);parent.add(base);base.add(hall);
  // Bake the limestone, verdigris and gilt trim into two static vertex-colour batches.
  const masonry={position:[],normal:[],color:[]},trim={position:[],normal:[],color:[]};
  const pale=0xe9d7ae,stone=0xb9a688,bronze=0xb97627,sun=0xffce60,roof=0x196364,dark=0x123e47;
  function part(geo,color,x,y,z,rx=0,ry=0,rz=0){
   const out=(color===bronze||color===sun)?trim:masonry,c=new T.Color(color);
   geo.applyMatrix4(new T.Matrix4().makeRotationFromEuler(new T.Euler(rx,ry,rz,'YXZ')).setPosition(x,y,z));
   const {position:p,normal:n}=geo.attributes;
   for(let i=0;i<(geo.index?.count??p.count);i++){
    const j=geo.index?geo.index.getX(i):i;
    out.position.push(p.getX(j),p.getY(j),p.getZ(j));out.normal.push(n.getX(j),n.getY(j),n.getZ(j));
    out.color.push(c.r,c.g,c.b)
   }
   geo.dispose()
  }
  const block=(color,x,y,z,w,h,d,rz=0)=>part(new T.BoxGeometry(w,h,d),color,x,y,z,0,0,rz);
  const column=(color,x,y,z,rt,rb,h,n=12)=>part(new T.CylinderGeometry(rt,rb,h,n),color,x,y,z);
  for(let i=0;i<3;i++)block([stone,0xd7c194,pale][i],0,.04+i*.064,0,1.23-i*.135,.074,1.32-i*.138);
  for(const x of [-.396,-.133,.133,.396])for(const z of (Math.abs(x)>.2?[-.431,-.146,.146,.431]:[-.431,.431])){
   block(stone,x,.225,z,.155,.062,.155);
   column(pale,x,.508,z,.047,.065,.531);
   for(const h of [.269,.73])column(bronze,x,h,z,.072,.072,.035);
   column(pale,x,.78,z,.104,.061,.074,8);
   block(pale,x,.831,z,.19,.053,.174)
  }
  block(roof,0,.488,-.094,.391,.61,.41);
  block(stone,0,.271,.16,.41,.12,.37);
  block(bronze,0,.356,.16,.293,.062,.275);
  block(stone,0,.865,0,1.114,.058,1.16);
  block(dark,0,.928,0,1.098,.082,1.137);
  block(sun,0,.985,0,1.181,.04,1.207);
  for(const s of [-1,1]){
   for(let j=-5;j<=5;j++)block(sun,j*.096,.928,.576*s,.032,.058,.023);
   for(let j=0;j<8;j++)block(j===0?stone:pale,0,1.014+j*.033,.561*s,1.07-j*.132,.034,.04);
   block(roof,s*.307,1.136,0,.716,.071,1.315,-s*.455);
   for(let i=-5;i<=5;i++)block(i%2?0x257378:0x347e79,s*.309,1.171,i*.116,.698,.028,.021,-s*.455);
   for(const j of [-1,1])block(sun,s*.299,1.14,j*.664,.71,.053,.04,-s*.455);
   block(bronze,s*.625,.995,0,.043,.071,1.365);
   part(new T.TorusGeometry(.083,.014,6,16),bronze,0,1.102,s*.597);
   for(let j=-1;j<2;j++)block(stone,0,.136-j*.048,s*(.666+j*.102),.535,.078,.117);
  }
  block(sun,0,1.326,0,.077,.074,1.407);
  for(const z of [-.626,0,.626]){
   column(bronze,0,1.395,z,.033,.081,.118);
   part(new T.OctahedronGeometry(.061),sun,0,1.488,z);
  }
  for(const data of [masonry,trim]){
   const geo=new T.BufferGeometry();
   for(const k in data)geo.setAttribute(k,new T.Float32BufferAttribute(data[k],3));
   const gilt=data===trim;
   const mesh=new T.Mesh(geo,new T.MeshStandardMaterial({vertexColors:true,metalness:gilt?.38:.02,roughness:gilt?.31:.76}));
   mesh.castShadow=mesh.receiveShadow=true;hall.add(mesh)
  }
  const accent=new T.MeshStandardMaterial({color:gold,emissive:gold,emissiveIntensity:.29,roughness:.24});
  const jewel=new T.Mesh(new T.OctahedronGeometry(.137),accent);
  jewel.position.set(0,.568,.219);jewel.scale.y=1.41;hall.add(jewel);
  for(const s of [-1,1]){
   const seal=new T.Mesh(new T.OctahedronGeometry(.068),accent);
   seal.position.set(0,1.102,s*.609);hall.add(seal)
  }
  function band(r,w,color){
   const m=new T.Mesh(new T.RingGeometry(r,r+w,96,1,pi/2),new T.MeshBasicMaterial({color,side:T.DoubleSide,toneMapped:false}));
   // Bend each segment over the terrain lip without moving the capture point.
   const p=m.geometry.attributes.position;
   for(let i=0;i<p.count;i++){
    const x=p.getX(i)+center.x,z=-p.getY(i)+center.z;
    const row=Math.round(z/.8660254+24.5),col=Math.round(x+24.75-.5*(row%2));
    const near=points[row*50+col];
    p.setZ(i,Math.max(0,near.y-center.y))
   }
   m.position.y=.058;m.rotation.x=-pi/2;base.add(m);return m
  }
  band(1.123,.108,0x654928);const rim=band(1.138,.073,gold);rim.position.y+=.004;
  const arc=band(1.248,.077,gold);
  for(let i=0;i<8;i++){
   const a=i*pi/4,beacon=new T.Mesh(new T.OctahedronGeometry(i%2?.063:.088),accent);
   beacon.position.set(1.174*Math.sin(a),.102,1.174*Math.cos(a));base.add(beacon)
  }
  let covered=false;
  return (site,occupied,time)=>{
   const [owner,progress,claim]=site,c=colors[owner]??gold;
   rim.material.color.setHex(c);accent.color.setHex(c);accent.emissive.setHex(c);
   jewel.rotation.y=time*.82;
   arc.visible=progress>0&&claim>=0;
   arc.geometry.setDrawRange(0,Math.floor(96*clamp(progress/12))*6);
   arc.material.color.setHex(colors[claim]??gold);
   if(covered!==occupied){
    covered=occupied;
    for(const mesh of hall.children){
     const m=mesh.material;
     mesh.castShadow=!covered;m.transparent=covered;m.depthWrite=!covered;m.opacity=covered?.19:1;m.needsUpdate=true
    }
   }
  }
 }
 // Rigid pieces share one skeleton per miniature, independent of team and material.
 const rigs=new WeakMap();
 function rig(obj,kind){
  const horse=kind===6||kind===8,siege=kind===7||kind===10,refined=obj.userData.refined;
  const bones=Array.from({length:11},()=>new T.Bone());
  for(let i=1;i<=10;i++)bones[0].add(bones[i]);
  for(let i=1;i<=(horse?4:2);i++){
   const sign=i%2?-1:1,front=i>2,upper=bones[i],lower=bones[i+4];
   if(siege){upper.position.set(0,refined?.387:.379,(i===1?-1:1)*(refined?.734:.735));continue}
   if(horse){
    upper.position.set(sign*.19,refined?(front?1.046:1.035):.99,refined?(front?.43:-.55):(front?.5:-.5));
    lower.position.set(sign*.19,refined?(front?.534:.509):.51,refined?(front?(sign>0?.56:.404):-.635-sign*.151):(front?1:-1)*(.5+sign*.14))
   }else{
    upper.position.set(sign*.13,refined?.863:.84,0);
    lower.position.set(sign*(refined?.188:.16),refined?.48:.46,refined?.095+sign*.137:sign*.105)
   }
   upper.add(lower);lower.position.sub(upper.position)
  }
  for(let i=9;i<=10;i++)bones[i].position.set((i===9?-1:1)*(refined?.299:.267),
   (refined?1.304:1.314)+(horse?(refined?.613:.52):0),horse&&!refined?-.09:0);
  if(siege)bones[9].position.set(0,2.6,0);
  const pieces=obj.children.slice();
  obj.add(bones[0]);obj.updateMatrixWorld(true);
  const skeleton=new T.Skeleton(bones);
  for(const piece of pieces){
   const geo=piece.geometry,labels=geo.attributes.joint;
   if(!geo.attributes.skinIndex){
    const ids=new Uint16Array(labels.count*4),w=new Uint8Array(ids.length);
    for(let i=0;i<labels.count;i++){ids[i*4]=labels.getX(i);w[i*4]=255}
    geo.setAttribute('skinIndex',new T.BufferAttribute(ids,4));
    geo.setAttribute('skinWeight',new T.BufferAttribute(w,4,true));
    geo.computeBoundingSphere()
   }
   const part=new T.SkinnedMesh(geo,piece.material);
   part.boundingSphere=geo.boundingSphere.clone();part.boundingSphere.radius+=1;
   part.castShadow=part.receiveShadow=true;part.bind(skeleton,new T.Matrix4());
   obj.remove(piece);obj.add(part)
  }
  rigs.set(obj,{skeleton,bones,horse,siege,kind})
 }
 function release(obj){rigs.get(obj)?.skeleton.dispose();rigs.delete(obj)}
 function pose(obj,step,travel,force,hit,distance){
  const {bones:b,horse,siege,kind}=rigs.get(obj);
  const phase=step*tau,beat=Math.sin(phase)*travel;
  b[0].rotation.x=-hit*.095+force*(kind===9?-.12:.095);
  b[0].position.z=force*(kind===9||kind===7?-.18:.115)-hit*.066;
  if(siege){
   b[1].rotation.x=b[2].rotation.x=distance/(obj.scale.x*.388);
   if(kind===10)b[9].rotation.x=force*1.18;
   return
  }
  for(let i=1;i<=(horse?4:2);i++){
   const angle=phase+(i%2?0:pi)+(i>2?pi+.29:0);
   b[i].rotation.x=Math.sin(angle)*travel*(horse?.46:.54);
   b[i+4].rotation.x=-Math.max(0,Math.cos(angle))*travel*(horse?.49:.67)
  }
  b[0].position.y=travel*(horse?.093:.065)*Math.abs(Math.sin(phase));
  b[0].rotation.z=beat*(horse?.021:.042);
  const archer=kind===2||kind===8;
  b[9].rotation.x=-beat*.19+force*(kind===9?-.21:archer?.26:kind===6?.59:kind===0?.42:1.03);
  b[10].rotation.x=beat*.15-force*(archer?.42:.18);
  b[9].rotation.y=force*(archer?-.3:kind===9?-.78:.23)
 }
 // Phase 0 strikes precede movement. Mobile fire and healing follow the resolved path.
 function effects(parent,points){
  const shaft=new T.CylinderGeometry(.019,.013,1,6),sphere=new T.IcosahedronGeometry(1,1);
  const up=V(0,1,0),pool=[],instances=new T.Group();
  parent.add(instances);
  function piece(index){
   if(!pool[index]){
    const m=new T.Mesh(sphere,new T.MeshBasicMaterial({transparent:true,depthWrite:false,toneMapped:false}));
    instances.add(m);pool.push(m)
   }
   const m=pool[index];
   m.visible=true;m.geometry=sphere;m.material.opacity=1;return m
  }
  return (shots,k)=>{
   let count=0;
   for(const [,team,kind,p,,target,phase] of shots){
    const u=phase===0?k/.36:phase===1?(k-.68)/.31:(k-.79)/.21;
    if(u<=0||u>=1)continue;
    const healing=phase===2,heavy=[7,10,20].includes(kind),musket=kind===9;
    const start=points[p].clone(),end=points[target].clone();
    start.y+=kind>=11?1.04:kind===10?1.23:kind===8?.76:.51;end.y+=.37;
    const color=healing?0x65ffa8:musket?0xffd272:heavy?0xffad48:0xffedc3;
    if((healing||kind===2||kind>=7)&&u<.76){
     const m=piece(count++),a=u/.76;
     m.position.copy(start).lerp(end,a);
     const arc=kind===10?2.2:musket||kind===20?.03:.34;
     m.position.y+=4*arc*a*(1-a);
     m.material.color.setHex(color);
     if(kind===10||kind===20||healing)m.scale.setScalar(healing?.075:.093);
     else{
      const dir=end.clone().sub(start);dir.y+=4*arc*(1-2*a);
      m.geometry=shaft;m.quaternion.setFromUnitVectors(up,dir.normalize());
      m.scale.set(1,musket?.52:heavy?.49:.31,1)
     }
    }
    if((musket||kind===20)&&u<.54){
     const haze=piece(count++);
     haze.position.copy(start);haze.position.y+=u*.36;haze.scale.setScalar(.067+u*.32);
     haze.material.color.setHex(u<.18?0xffda84:0xdfd4bc);haze.material.opacity=1-u/.54
    }
    if(u>.68){
     const impact=piece(count++),s=(u-.68)/.32;
     impact.position.copy(end);impact.scale.setScalar((heavy?.4:.193)*Math.sqrt(s));
     impact.material.color.setHex(color);impact.material.opacity=1-s
    }
   }
   for(let i=count;i<pool.length;i++)pool[i].visible=false
  }
 }
 function timeline(parent,points,map,records){
  const paint=effects(parent,points);
  const direction=(a,b)=>Math.atan2(b.x-a.x,b.z-a.z);
  const turn=(a,b,t)=>a+Math.atan2(Math.sin(b-a),Math.cos(b-a))*ease(t);
  // Preserve the last resolved facing and distance across idle turns, also after seeking.
  const poses=new WeakMap(),heading=new Map(),wheels=new Map();
  for(const f of records){
   const prev=records[f.round-1],path=new Map((f.paths||[]).map(([id,p])=>[id,p]));
   for(const [id,,,p,,target,phase] of f.shots||[])if(!phase)heading.set(id,direction(points[p],points[target]));
   for(const unit of f.units){
    const [id,,kind,p]=unit,from=path.get(id)??prev?.byID.get(id)?.[3]??p;
    if(from!==p){
     heading.set(id,direction(points[from],points[p]));
     if(kind===7||kind===10)wheels.set(id,(wheels.get(id)||0)+1)
    }
    poses.set(unit,[heading.get(id),wheels.get(id)||0])
   }
   for(const [id,,,p,,target,phase] of f.shots||[])if(phase)
   {
    const yaw=direction(points[p],points[target]),state=poses.get(f.byID.get(id));
    heading.set(id,yaw);if(state)state[0]=yaw
   }
  }
  let shown=null,aim,via,impacts,range;
  return (army,f,next,k,control)=>{
   if(shown!==f){
    shown=f;aim=new Map();via=new Map();impacts=new Map();range=[];
    if(next!==f){
     for(const s of next.shots||[]){
      aim.set(s[0],s);
      if(s[6]!==2)impacts.set(s[4],s[6]===1?.91:.27)
     }
     for(const [id,p] of next.paths||[])via.set(id,p)
    }
    for(const anchors of map.anchors){
     const center=points[anchors[0]].clone().lerp(points[anchors.at(-1)],.5);
     range.push(f.units.some(([id,,,p])=>{
      const to=points[next.byID.get(id)?.[3]??p],from=points[p];
      return from.distanceToSquared(center)<.79||to.distanceToSquared(center)<.79||
         (via.has(id)&&points[via.get(id)].distanceToSquared(center)<.79)
     }))
    }
   }
   f.sites.forEach((site,i)=>control[i](site,range[i],f.round+k));
   const modern=!!next.shots;
   const t=modern?clamp((k-.34)/.36):k,move=ease(t);
   for(const [id,team,kind,p,hp] of f.units){
    const obj=army.get(id),dest=next.byID.get(id),a=points[p],b=points[dest?.[3]??p];
    const middle=points[via.get(id)];
    const shot=aim.get(id),other=map.bases.map((_,j)=>(team+1+j)%map.bases.length).find(j=>j!==team&&f.sides[j][0]);
    const rest=points[map.bases[other??team]];
    const running=a!==b||!!middle;
    const distance=middle?2:Math.hypot(b.x-a.x,b.z-a.z);
    const [headingAtStart,odometer]=poses.get(f.byID.get(id));
    const start=headingAtStart??direction(a,rest);
    let yaw=start;
    if(running){
     if(middle){
      if(move<.5)obj.position.copy(a).lerp(middle,move*2);
      else obj.position.copy(middle).lerp(b,move*2-1);
      yaw=turn(direction(a,middle),direction(middle,b),(t-.33)/.34)
     }else{
      obj.position.copy(a).lerp(b,move);yaw=direction(a,b)
     }
     yaw=turn(start,yaw,t/.23)
    }else obj.position.copy(a);
    if(running&&a.y!==b.y)obj.position.y+=Math.sin(pi*move)*Math.abs(b.y-a.y)*.52;
    let attack=0;
    if(shot){
     const ph=shot[6],u=ph===0?k/.36:ph===1?(k-.68)/.31:(k-.79)/.21;
     yaw=turn(yaw,direction(points[shot[3]],points[shot[5]]),u/.32);
     attack=Math.sin(pi*clamp(u))
    }
    obj.rotation.y=yaw;
    const harm=impacts.get(id)??(!modern&&dest&&dest[4]<hp?.72:-1);
    const recoil=harm<0?0:Math.sin(pi*clamp((k-harm+.062)/.16));
    pose(obj,move*(distance>1.3?2:1),running?Math.sin(pi*t)**.55:0,attack,recoil,odometer+move*distance)
   }
   paint(next===f?[]:next.shots||[],k)
  }
 }
 return {sanctuary,rig,release,timeline}
})();
