// EP2 • Continuous tabletop surface. Textures are synthesised once from the public map.
// One world projection keeps adjacent hexes aligned in every camera orientation.
const FieldSurface=(()=>{
 const T=THREE, W=51.5, tau=Math.PI*2, rad=1/Math.sqrt(3), PI=Math.PI;
 const corner=Array.from({length:6},(_,i)=>[rad*Math.sin(i*tau/6),rad*Math.cos(i*tau/6)]);
 const biome={'.':'#707e4d','^':'#939050',T:'#35543a','~':'#546d58',W:'#25667a',
              '#':'#656356','$':'#877560','*':'#927246'};
 function randomStream(seed){
  return ()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296)
 }
 function cloth(n){
  const el=document.createElement('canvas');el.width=el.height=n;
  return el.getContext('2d',{willReadFrequently:true})
 }
 function image(ctx){
  const tex=new T.CanvasTexture(ctx.canvas);tex.colorSpace=T.SRGBColorSpace;tex.anisotropy=4;
  return tex
 }
 function path(g,points){
  g.beginPath();g.moveTo(...points[0]);for(let k=1;k<points.length;k++)g.lineTo(...points[k]);
 }
 function near(i,j){
  const y=Math.floor(i/50),odd=y%2,x=i%50;
  const xx=x+[odd,1,odd,odd-1,-1,odd-1][j],yy=y+[1,0,-1,-1,0,1][j];
  return xx<0||xx>=50||yy<0||yy>=50?-1:yy*50+xx
 }
 function texture(map,points,rand){
  const n=2048,scale=n/W,g=cloth(n),under=cloth(n);
  const u=x=>n/2+x*scale;
  under.fillStyle=biome['.'];under.fillRect(0,0,n,n);
  points.forEach(({x,z},i)=>{
   const t=map.tiles[i];under.fillStyle=biome[t]||biome['.'];
   path(under,corner.map(([a,b])=>[u(x+a*1.045),u(z+b*1.045)]));under.fill()
  });
  g.filter='blur(6px)';g.drawImage(under.canvas,0,0);g.filter='none';
  // Value noise at several scales, mixed in pigment space for soft bands of ochre and moss.
  const raster=g.getImageData(0,0,n,n),pix=raster.data;
  const grid=Float32Array.from({length:65536},()=>rand()-.5);
  function noise(x,y){
   let a=x|0,b=y|0; x-=a;y-=b;
   x=x*x*(3-2*x);y=y*y*(3-2*y);
   const i=(a&255)+((b&255)<<8),j=((a+1)&255)+((b&255)<<8);
   return (1-y)*(grid[i]*(1-x)+grid[j]*x)+y*(grid[(i+256)&65535]*(1-x)+grid[(j+256)&65535]*x)
  }
  for(let y=0,k=0;y<n;y++)for(let x=0;x<n;x++,k+=4){
   const large=noise(x*.009,y*.009),mid=noise(x*.035,y*.035);
   const fine=noise(x*.128,y*.128),dust=noise(x*.41,y*.41);
   const warm=large+.62*mid+.33*fine+.14*dust;
   let v=fine*14+dust*18+(rand()-.5)*19+mid*12+large*10;
   if(pix[k+2]>pix[k+1]){
    const shimmer=Math.sin(y*.92+large*12+mid*4+fine*.78);
    v=mid*13+large*14+shimmer*3+(rand()-.5)*4;
    pix[k]+=v*.7;pix[k+1]+=v;pix[k+2]+=v*1.1
   }else{
    const straw=Math.max(0,warm-.17);
    pix[k]+=v+warm*33+straw*35;pix[k+1]+=v+warm*12+straw*8;pix[k+2]+=v*.72-warm*6+straw*22
   }
  }
  g.putImageData(raster,0,0);
  function halo(x,z,r,shade){
   const a=g.createRadialGradient(u(x),u(z),0,u(x),u(z),r*scale);
   a.addColorStop(0,shade);a.addColorStop(1,'transparent');
   g.fillStyle=a;g.fillRect(u(x-r),u(z-r),2*r*scale,2*r*scale)
  }
  for(const i of map.bases)halo(points[i].x,points[i].z,2.85,'#a28057e6');
  for(const anchors of map.anchors)for(const i of anchors)halo(points[i].x,points[i].z,1.96,'#bca16e9c');
  points.forEach(({x,z,y},i)=>{
   const t=map.tiles[i],wet=t==='W'||t==='~';
   if(t==='T'||t==='#')halo(x,z,.74,'#292d1fc9');
   if(t==='$'||t==='*')halo(x,z,.66,'#46392acb');
   if(t==='~')halo(x,z,.55,'#376c70aa');
   // Broken strokes at banks and at the foot of raised rock shelves.
   for(let j=0;j<6;j++){
    const k=near(i,j);if(k<0)continue;
    const other=map.tiles[k],high=points[k].y>y+.15;
    if(other===t||(!high&&other!=='W'&&!wet))continue;
    const a=corner[j],b=corner[(j+1)%6];
    const water=t==='W',coast=other==='W',edge=water||coast;
    if(t==='~'&&other==='~')continue;
    for(let h=0;h<3;h++){
     const stroke=[];
     for(let s=0;s<=9;s++){
      const w=s/9,r=.978-h*.067+(rand()-.5)*.064;
      stroke.push([u(x+(a[0]*(1-w)+b[0]*w)*r),u(z+(a[1]*(1-w)+b[1]*w)*r)])
     }
     g.strokeStyle=water?['#c6ebdbaa','#71c8c399','#4ba5aa77'][h]:
           coast?['#cfb282bb','#c3a26f88','#a5966455'][h]:high?['#262d22aa','#242d2066','#2e34281c'][h]:'#b9a87340';
     g.lineWidth=(edge?1.8:2.3)+h;path(g,stroke);g.stroke()
    }
   }
   if(wet){
    for(let k=0;k<(t==='W'?10:4);k++){
     const px=u(x+rand()*.8-.4),pz=u(z+rand()*.75-.375);
     g.strokeStyle=rand()<.74?'#93d3c956':'#152f3b4a';g.lineWidth=.42+rand()*.73;
     g.beginPath();g.moveTo(px-3,pz);g.quadraticCurveTo(px,pz+rand()*2-1,px+rand()*6,pz-.65);g.stroke()
    }
   }else{
    for(let h=0;h<11;h++){
     const X=u(x+rand()-.5),Z=u(z+rand()-.5);
     g.strokeStyle=rand()<.55?'#e5d89547':'#26341954';g.lineWidth=.62;
     g.beginPath();
     for(let k=0;k<5;k++){
      const a=X+rand()*5,b=Z+rand()*4;g.moveTo(a,b);g.lineTo(a+.12+rand()*1.1,b-.9-rand()*1.52)
     }
     g.stroke()
    }
   }
  });
  // Weathered votive paving. Project into the soil so the ancient road cannot
  // obscure a wall, mineral, tree or unit on an adjacent hex.
  for(const pair of map.anchors){
   const c=points[pair[0]].clone().lerp(points[pair.at(-1)],.5);
   g.save();g.translate(u(c.x),u(c.z));g.scale(scale,scale);
   for(let j=0;j<4;j++){
    const radius=.53+.188*j,count=12+4*j;
    for(let i=0;i<count;i++){
     const a=(i+(j%2)*.5)*tau/count,b=a+tau/count-.019;
     if(j===3&&rand()<.23)continue;
     g.beginPath();g.arc(0,0,radius,a,b);g.arc(0,0,radius+.161+rand()*.018,b,a,true);
     g.closePath();g.fillStyle=['#c8b78aca','#d5cba4af','#a99069b5','#908365bf'][i%4];g.fill();
     g.strokeStyle='#5e5039b5';g.lineWidth=.017;g.stroke()
    }
   }
   for(let i=0;i<8;i++){
    g.rotate(tau/8);
    for(let j=0;j<5;j++){
     const r=1.37+.204*j,px=c.x-r*Math.sin((i+1)*tau/8),pz=c.z+r*Math.cos((i+1)*tau/8);
     const idx=50*Math.round(pz/.8660254+24.5);
     if(!['.','^'].includes(map.tiles[idx+Math.round(px+24.75-(idx/50%2)*.5)]))continue;
     g.fillStyle='#d5bc8c';g.globalAlpha=.41-j*.067;
     g.fillRect(-.162+rand()*.081,r,.288+rand()*.052,.155);
     g.globalAlpha=1
    }
   }
   g.restore()
  }
  return image(g)
 }
 function meshSurface(points,map,soil,group){
  const position=[],uv=[],rgb=[],index=[];
  const faces=[],tones=[],sides=[];
  const base=new T.Color('#77614b'),shadow=new T.Color('#41372e'),limestone=new T.Color('#938365');
  function side(p,q,r,s,low,top){
   const k=faces.length/3;
   for(const a of [p,q,r,s])faces.push(...a);
   for(const col of [top,top,low,low])tones.push(col.r,col.g,col.b);
   sides.push(k,k+1,k+2,k,k+2,k+3)
  }
  points.forEach(({x,y,z},i)=>{
   const t=map.tiles[i],start=position.length/3;
   function point(a,b,h,shade){
    position.push(x+a,h,z+b);rgb.push(shade,shade,shade);uv.push(.5+(x+a)/W,.5-(z+b)/W)
   }
   point(0,0,y,1);
   for(const [a,b] of corner)point(a,b,y,1);
   for(let j=0;j<6;j++){
    const m=(j+1)%6,other=near(i,j),low=other<0?-.431:points[other].y;
    index.push(start,start+j+1,start+m+1);
    if(low>=y-.001)continue;
    const at=(v,h,r=1)=>[x+corner[v][0]*r,h,z+corner[v][1]*r];
    const lip=y-Math.min(.057,(y-low)*.29);
    side(at(j,y),at(m,y),at(m,lip),at(j,lip),base,t==='^'?limestone:base);
    side(at(j,lip),at(m,lip),at(m,low),at(j,low),shadow,t==='^'?limestone:base)
   }
  });
  function install(v,col,ids,mat,tex){
   const geo=new T.BufferGeometry();
   geo.setIndex(ids);geo.setAttribute('position',new T.Float32BufferAttribute(v,3));
   if(tex)geo.setAttribute('uv',new T.Float32BufferAttribute(tex,2));
   geo.setAttribute('color',new T.Float32BufferAttribute(col,3));geo.computeVertexNormals();
   const obj=new T.Mesh(geo,mat);obj.receiveShadow=true;obj.castShadow=!tex;group.add(obj)
  }
  install(position,rgb,index,new T.MeshStandardMaterial({map:soil,vertexColors:true,roughness:.97}),uv);
  install(faces,tones,sides,new T.MeshStandardMaterial({vertexColors:true,side:T.DoubleSide,roughness:1}))
 }
 function crown(){
  const pos=[];
  for(let j=0;j<3;j++){
   const n=10,y=.02+j*.226,r=1-j*.193;
   for(let k=0;k<n;k++){
    const pt=(idx,s,h)=>[Math.cos(idx*tau/n+j)*s,h,Math.sin(idx*tau/n+j)*s];
    const a=pt(k,r*.79,y),b=pt(k+.5,r*1.08,y-.063),c=pt(k+1,r*.79,y),top=pt(k,0,y+.57);
    pos.push(...a,...top,...b,...b,...top,...c,...a,...b,...c)
   }
  }
  const g=new T.BufferGeometry();g.setAttribute('position',new T.Float32BufferAttribute(pos,3));g.computeVertexNormals();return g
 }
 function build(group,map,points,scatter){
  const rand=randomStream((Number(map.seed)%99991)^19613);
  meshSurface(points,map,texture(map,points,randomStream(81037)),group);
  const grass=[],stones=[],fir=[],trunks=[],sedges=[],heads=[],shelves=[];
  points.forEach(({x,y,z},i)=>{
   const type=map.tiles[i],wet=type==='~',plain=type==='.'||type==='^';
   if(type==='T')for(let k=0;k<3;k++){
    const a=k*tau/3+i*.29,X=x+.21*Math.cos(a),Z=z+.21*Math.sin(a),H=.58+rand()*.54,r=.193+H*.092;
    trunks.push([X,y+.158,Z,.04,.312,.04,0x583d26]);
    fir.push([X,y+.141,Z,r,H*.84,r,[0x294c35,0x385d3c,0x486b3b,0x2c5744][Math.floor(rand()*4)],.04,a])
   }
   const shore=type!=='W'&&corner.some((_,j)=>map.tiles[near(i,j)]==='W');
   for(let j=0;j<6;j++){
    const q=near(i,j);if(q<0)continue;
    const bank=map.tiles[q]==='W'&&type!=='W',cliff=type==='^'&&points[q].y<y-.17;
    if(!bank&&!cliff)continue;
    const [a,b]=corner[j],[c,d]=corner[(j+1)%6];
    if(bank&&rand()<.46)for(let h=0;h<6;h++){
     const t=rand()*.47+.14,r=rand()*.138+.91,xx=x+(a+(c-a)*t)*r,zz=z+(b+(d-b)*t)*r;
     const height=.132+rand()*.216,foot=r>1?points[q].y:y;
     sedges.push([xx,foot+.48*height,zz,.011,height,.011,h%2?0x9b954b:0x777c39]);
     if(h%3===0)heads.push([xx,foot+height,zz,.019,.083,.019,0x784424])
    }
    if(cliff)for(let h=0;h<5;h++){
     const t=(h+.5)/5,xx=x+(a+(c-a)*t)*1.015,zz=z+(b+(d-b)*t)*1.015;
     const height=(y-points[q].y)*(.5+rand()*.51);
     shelves.push([xx,points[q].y+height*.35,zz,.082+rand()*.075,height*.61,.091,[0x736148,0x958160,0x837457][h%3],.19,j*.21])
    }
   }
   const rocky=type==='#'||type==='$'||type==='*'||shore;
   if(rocky||rand()<.112)for(let j=0;j<(rocky?9:3);j++){
    const a=rand()*tau,r=rand()*.439,b=.015+rand()*(rocky?.08:.034);
    stones.push([x+r*Math.cos(a),y+b*.16,z+r*Math.sin(a),b*1.32,b*.61,b,[0x726951,0x968468,0x565142][j%3],.3,a])
   }
   if(wet||type==='T'||(plain&&rand()<.49)){
    for(let cl=0;cl<(wet?3:2);cl++){
     const X=x+rand()*.73-.365,Z=z+rand()*.73-.365;
     for(let j=0;j<(wet?7:4);j++){
      const h=(wet?.088:.026)+rand()*(wet?.134:.074);
      const palette=wet?[0x787e40,0x979256,0x4c663b]:type==='^'?[0xb49a52,0x867838,0x968545]:[0x566b2c,0x75883e,0x999546];
      grass.push([X+.09*rand(),y+h*.39,Z+rand()*.075,.014,h,.012,palette[j%3],rand()*.94-.47,rand()*tau])
     }
    }
   }
  });
  if(sedges.length){
   scatter(group,new T.CylinderGeometry(.7,1,1,4),sedges,false);
   scatter(group,new T.CylinderGeometry(.8,1,1,6),heads,false)
  }
  if(shelves.length)scatter(group,new T.DodecahedronGeometry(1,0),shelves);
  scatter(group,crown(),fir);
  scatter(group,new T.CylinderGeometry(.73,1,1,5),trunks);
  scatter(group,new T.IcosahedronGeometry(1,0),stones,false);
  scatter(group,new T.ConeGeometry(1,1,3),grass,false)
 }
 return {build}
})();
