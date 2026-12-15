import {fileURLToPath} from 'node:url'
import fs from 'node:fs'
import * as T from 'three'
export {T}
export const path=fileURLToPath(new URL('../../inputs/',import.meta.url))
export const V=(x=0,y=0,z=0)=>new T.Vector3(x,y,z),Q=()=>new T.Quaternion(),deg=Math.PI/180
export const rot=(x=0,y=0,z=0)=>Q().setFromEuler(new T.Euler(x*deg,y*deg,z*deg,'YXZ'))
export const aim=(a,b)=>Q().setFromUnitVectors(a.clone().normalize(),b.clone().normalize())
export const sub=(a,b)=>a.clone().sub(b),sum=(a,b)=>a.clone().add(b)
export const diff=(a,b)=>a.clone().invert().multiply(b)
export const clamp=(x,min=0,max=1)=>Math.max(min,Math.min(max,x))
export function smooth(a,b,t){const x=clamp((t-a)/(b-a));return x*x*(3-2*x)}
export const ease=(t,a,b,c,d)=>smooth(a,b,t)*(1-smooth(c,d,t))
export const v3=(v)=>V(...v)
const count={VEC3:3,SCALAR:1,VEC4:4,VEC2:2,MAT4:16},type={5121:Uint8Array,5123:Uint16Array,5125:Uint32Array,5126:Float32Array}
export function open(src){
 const file=fs.readFileSync(src),n=file.readUInt32LE(12),doc=JSON.parse(file.toString('utf8',20,20+n))
 const bin=file.subarray(28+n)
 const read=i=>{
  const a=doc.accessors[i],b=doc.bufferViews[a.bufferView]
  if(b.byteStride&&b.byteStride!==count[a.type]*type[a.componentType].BYTES_PER_ELEMENT)throw Error('stride')
  return new type[a.componentType](bin.buffer,bin.byteOffset+(b.byteOffset||0)+(a.byteOffset||0),a.count*count[a.type])
 }
 const ns={}, ids={},all=[],world=new T.Group()
 const put=(o,i)=>{
  const obj=new T.Object3D()
  if(ns[o.name])throw Error('duplicate '+o.name)
  ns[o.name]=obj;ids[o.name]=i;all[i]=obj;obj.name=o.name
  if(o.translation)obj.position.fromArray(o.translation)
  if(o.rotation)obj.quaternion.fromArray(o.rotation)
  if(o.scale)obj.scale.fromArray(o.scale)
  obj.base={p:obj.position.clone(),q:obj.quaternion.clone(),s:obj.scale.clone()}
  return obj
 }
 doc.nodes.forEach(put)
 doc.nodes.forEach((o,i)=>{for(const ch of o.children||[])all[i].add(all[ch])})
 for(const i of doc.scenes[doc.scene||0].nodes)world.add(all[i])
 const clips={}
 for(const a of doc.animations||[]){
  let length=0
  const keys=a.channels.map(c=>{
   const s=a.samplers[c.sampler],time=read(s.input),data=read(s.output),p=c.target.path
   const o=all[c.target.node],prop={rotation:'quaternion',scale:'scale',translation:'position'}[p]
   const interp=p==='rotation'?new T.QuaternionLinearInterpolant(time,data,4):s.interpolation==='STEP'?new T.DiscreteInterpolant(time,data,3):new T.LinearInterpolant(time,data,3)
   length=Math.max(length,time.at(-1))
   return t=>o[prop].fromArray(interp.evaluate(t))
  })
  clips[a.name]={length,set:u=>{for(const fn of keys)fn(u*length)}}
 }
 const reset=()=>{for(const obj of all){obj.position.copy(obj.base.p);obj.quaternion.copy(obj.base.q);obj.scale.copy(obj.base.s)}}
 world.updateMatrixWorld()
 for(const o of all)o.rest=o.matrixWorld.clone()
 function bounds(name){
  const mesh=doc.meshes[doc.nodes[ids[name]].mesh],b=new T.Box3()
  for(const p of mesh.primitives){
   let a=doc.accessors[p.attributes.POSITION]
   b.expandByPoint(v3(a.min)).expandByPoint(v3(a.max))
  }
  return b
 }
 const extra=[]
 let offset=bin.length
 function add(values,kind,ct=5126,target,range=false){
  const data=new type[ct](values)
  const bytes=Buffer.from(data.buffer),size=count[kind],a={bufferView:doc.bufferViews.length,componentType:ct,count:data.length/size,type:kind}
  const b={buffer:0,byteOffset:offset,byteLength:bytes.length}
  if(target)b.target=target
  if(range){a.min=Array(size).fill(Infinity);a.max=Array(size).fill(-Infinity)}
  for(let i=0;i<data.length;i++){
   if(!Number.isFinite(data[i]))throw Error('non-finite bake '+src)
   if(range){let j=i%size;a.min[j]=Math.min(a.min[j],data[i]);a.max[j]=Math.max(a.max[j],data[i])}
  }
  doc.bufferViews.push(b)
  const pad=(4-bytes.length%4)%4
  extra.push(bytes,Buffer.alloc(pad));offset+=bytes.length+pad
  return doc.accessors.push(a)-1
 }
 const matCache=new Map(),primCache=new Map()
 function mat(hex,metal=.04,rough=.48,alpha=1,glow=0){
  const key=[hex,metal,rough,alpha,glow].join('/')
  if(matCache.has(key))return matCache.get(key)
  const color=new T.Color(hex).toArray()
  const m={name:'Action '+key,pbrMetallicRoughness:{baseColorFactor:[...color,alpha],metallicFactor:metal,roughnessFactor:rough},doubleSided:true}
  if(glow)m.emissiveFactor=color.map(c=>c*glow)
  if(alpha<1)m.alphaMode='BLEND'
  const i=doc.materials.push(m)-1;matCache.set(key,i);return i
 }
 function part(geo,material){
  if(primCache.has(geo))return {...primCache.get(geo),material}
  if(!geo.attributes.normal)geo.computeVertexNormals()
  let p={attributes:{POSITION:add(geo.attributes.position.array,'VEC3',5126,34962,true),NORMAL:add(geo.attributes.normal.array,'VEC3',5126,34962)},material}
  if(doc.materials[material].normalTexture){
   if(!geo.attributes.tangent)geo.computeTangents()
   const t=geo.attributes.tangent
   for(let j=0;j<t.count;j++){
    if(Math.hypot(t.getX(j),t.getY(j),t.getZ(j))<.1){
     const normal=V().fromBufferAttribute(geo.attributes.normal,j)
     const dir=V(1,0,0).cross(normal).normalize()
     t.setXYZW(j,dir.x,dir.y,dir.z,1)
    }
   }
   p.attributes.TEXCOORD_0=add(geo.attributes.uv.array,'VEC2',5126,34962)
   p.attributes.TANGENT=add(geo.attributes.tangent.array,'VEC4',5126,34962)
  }
  if(geo.index)p.indices=add(geo.index.array,'SCALAR',5123,34963)
  primCache.set(geo,p);return p
 }
 function make(name,primitives,parent=null){
  const i=doc.nodes.length
  const node={name,extras:{effect:true},scale:[0,0,0]}
  if(primitives)node.mesh=doc.meshes.push({name,primitives})-1
  doc.nodes.push(node)
  const obj=put(node,i)
  if(parent){(doc.nodes[ids[parent]].children??=[]).push(i);ns[parent].add(obj)}
  else{doc.scenes[doc.scene||0].nodes.push(i);world.add(obj)}
  return obj
 }
 function bake(name,times,fn){
  const a={name,samplers:[],channels:[]}
  const ti=add(times,'SCALAR',5126,undefined,true)
  const outs=all.map(o=>[[],[],[]])
  for(let i=0;i<times.length;i++){
   reset()
   fn(i/(times.length-1),i)
   for(const [j,o] of all.entries()){
    const [p,q,s]=outs[j]
    o.position.toArray(p,i*3);o.scale.toArray(s,i*3)
    o.quaternion.normalize()
    if(i&&o.quaternion.dot(Q().fromArray(q,i*4-4))<0)o.quaternion.set(-o.quaternion.x,-o.quaternion.y,-o.quaternion.z,-o.quaternion.w)
    o.quaternion.toArray(q,i*4)
   }
  }
  for(const [i,o] of all.entries())for(const [j,path]of ['translation','rotation','scale'].entries()){
   const stride=j===1?4:3,base=[o.base.p,o.base.q,o.base.s][j].toArray(),data=outs[i][j]
   if(data.every((v,k)=>Math.abs(v-base[k%stride])<.000001))continue
   a.channels.push({target:{node:i,path},sampler:a.samplers.length})
   a.samplers.push({input:ti,output:add(data,j===1?'VEC4':'VEC3'),interpolation:'LINEAR'})
  }
  if(!a.channels.length)throw Error('empty '+name)
  doc.animations.push(a)
 }
 function write(dst){
  doc.buffers[0].byteLength=offset
  let json=Buffer.from(JSON.stringify(doc));json=Buffer.concat([json,Buffer.alloc((4-json.length%4)%4,32)])
  const h=new Uint32Array([0x46546c67,2,28+json.length+offset,json.length,0x4e4f534a])
  fs.writeFileSync(dst,Buffer.concat([Buffer.from(h.buffer),json,Buffer.from(new Uint32Array([offset,0x004e4942]).buffer),bin,...extra]))
 }
 return {add,doc,all,ns,ids,read,clips,world,bounds,reset,bake,mat,part,make,write}
}
