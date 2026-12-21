// Offline geometry from Blender, independent of fetch() and file:// CORS rules.
const Northstar = (() => {
  const T=THREE, [swatches,packed]=NorthstarData;
  const source=new Map(), templates=new Map();
  const paint = [
    ['174ac6','56aaff','0e255f'],['c02920','ff7c48','691817'],
    ['13894a','61ee94','104527'],['7733b7','ca8eff','42196a']
  ];
  async function unpack(data){
    const bytes=Uint8Array.from(atob(data),s=>s.charCodeAt(0));
    const stream=new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'));
    const view=new DataView(await new Response(stream).arrayBuffer());
    const groups=[[],[]];
    let cursor=0;
    while(cursor<view.byteLength){
      const [name,[hex,metal]]=swatches[view.getUint8(cursor++)];
      const joint=view.getUint8(cursor++);
      const count=view.getUint32(cursor,true), size=view.getUint32(cursor+4,true);
      cursor+=8;
      const vertex=new Float32Array(count*3), normal=new Int8Array(count*3);
      for(let i=0;i<count;i++,cursor+=9)for(let k=0;k<3;k++){
        vertex[3*i+k]=view.getInt16(cursor+2*k,true)/4096;
        normal[3*i+k]=view.getInt8(cursor+6+k);
      }
      const indices=new Uint32Array(size);
      for(let i=0;i<size;i++,cursor+=4)indices[i]=view.getUint32(cursor,true);
      groups[Number(metal>.45)].push({name,hex,joint,vertex,normal,indices});
    }
    return groups.map((parts,metal)=>{
      const size=parts.reduce((s,p)=>s+p.vertex.length,0);
      const joints=new Uint8Array(size/3), positions=new Float32Array(size), normals=new Int8Array(size);
      const index=new Uint32Array(parts.reduce((s,p)=>s+p.indices.length,0)), colors=[];
      let k=0,j=0;
      for(const p of parts){
        joints.fill(p.joint,k/3,(k+p.vertex.length)/3);
        positions.set(p.vertex,k);normals.set(p.normal,k);
        for(const n of p.indices)index[j++]=n+k/3;
        colors.push([p.name,p.hex,k,k+p.vertex.length]);k+=p.vertex.length;
      }
      const geo=new T.BufferGeometry();
      geo.setAttribute('joint',new T.BufferAttribute(joints,1));
      geo.setAttribute('position',new T.BufferAttribute(positions,3));
      geo.setAttribute('normal',new T.BufferAttribute(normals,3,true));
      geo.setIndex(new T.BufferAttribute(index,1));
      const material=new T.MeshStandardMaterial({side:T.DoubleSide,vertexColors:true,
        roughness:metal?.305:.79,metalness:metal?.32:.025});
      return {geo,material,colors,size};
    });
  }
  async function ready(){
    if(!globalThis.DecompressionStream)return;
    await Promise.all(Object.keys(packed).map(async id=>{
      const pair=await Promise.all(packed[id].map(unpack));
      source.set(Number(id),pair);
    }));
  }
  function make(id,side,age,field){
    if(!source.has(id))return null;
    const key=[id,side,age,field].join('/');
    if(!templates.has(key)){
      const obj=new T.Group();
      const [Field,Azure,Indigo]=paint[side];
      const tint={Field,Azure,Indigo,Dynasty:['','92623a','e5f4ff','ffb424'][age]};
      for(const {geo,material,colors,size} of source.get(id)[Number(field)]){
        const mesh=new T.BufferGeometry();
        mesh.setIndex(geo.index);
        for(const [k,v] of Object.entries(geo.attributes))mesh.setAttribute(k,v);
        const rgb=new Float32Array(size);
        for(const [name,hex,from,to] of colors){
          const color=new T.Color('#'+(tint[name]||hex));
          if(name==='Argent')color.multiplyScalar(1.32);
          for(let i=from;i<to;i+=3)color.toArray(rgb,i);
        }
        mesh.setAttribute('color',new T.BufferAttribute(rgb,3));
        const part=new T.Mesh(mesh,material);
        part.castShadow=part.receiveShadow=true;
        obj.add(part);
      }
      const bounds=new T.Box3().setFromObject(obj);
      obj.userData={height:bounds.max.y,span:Math.max(...bounds.getSize(new T.Vector3()).toArray()),refined:true};
      templates.set(key,obj);
    }
    return templates.get(key).clone();
  }
  return {ready,make};
})();
