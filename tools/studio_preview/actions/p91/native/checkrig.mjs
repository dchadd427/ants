import fs from 'node:fs'
import * as T from 'three'
import {MeshBVH} from 'three-mesh-bvh'
const source=process.argv[2]||'Art/swimmer.glb'
const bin=fs.readFileSync(source),end=20+bin.readUInt32LE(12)
const g=JSON.parse(bin.toString('utf8',20,end))
function acc(id){
 const a=g.accessors[id],v=g.bufferViews[a.bufferView],ctors={5121:Uint8Array,5126:Float32Array,5123:Uint16Array,5125:Uint32Array}
 const C=ctors[a.componentType]
 return new C(bin.buffer,bin.byteOffset+end+8+(v.byteOffset||0)+(a.byteOffset||0),a.count*({MAT4:16,SCALAR:1,VEC3:3,VEC4:4}[a.type]))
}
const root=new T.Group(),meshes=[],nodes=g.nodes.map(o=>{
 const x=new T.Group();x.name=o.name
 if(o.translation)x.position.fromArray(o.translation)
 if(o.rotation)x.quaternion.fromArray(o.rotation)
 if(o.scale)x.scale.fromArray(o.scale)
 if(o.mesh!=null){
  for(let p of g.meshes[o.mesh].primitives){
   const geo=new T.BufferGeometry()
   geo.setAttribute('position',new T.BufferAttribute(acc(p.attributes.POSITION),3))
   if(p.indices!=null)geo.setIndex(new T.BufferAttribute(acc(p.indices).slice(),1))
   geo.boundsTree=new MeshBVH(geo)
   const m=new T.Mesh(geo);m.name=o.name;m.kit=o.extras?.kit;m.materialName=g.materials[p.material].name;m.idx=g.meshes[o.mesh].primitives.indexOf(p);x.add(m);meshes.push(m)
   if(o.skin!=null){
    const skin=g.skins[o.skin],mat=skin.inverseBindMatrices==null?skin.joints.flatMap(()=>new T.Matrix4().toArray()):acc(skin.inverseBindMatrices)
    m.skin=skin.joints.map((j,i)=>({j,B:new T.Matrix4().fromArray(mat,16*i),M:new T.Matrix4()}))
    m.weight=acc(p.attributes.WEIGHTS_0);m.joints=acc(p.attributes.JOINTS_0)
    m.p0=geo.attributes.position.array.slice()
   }
  }
 }
 return x
})
for(const i of g.scenes[g.scene??0].nodes)root.add(nodes[i])
g.nodes.forEach((o,i)=>{for(const c of o.children||[])nodes[i].add(nodes[c])})
const actions=g.animations.map(a=>{
 const tracks=a.channels.map(c=>{
  const s=a.samplers[c.sampler],prop=c.target.path
  if(s.interpolation&&s.interpolation!=='LINEAR')throw Error('unexpected')
  const C=prop==='rotation'?T.QuaternionKeyframeTrack:T.VectorKeyframeTrack
  return new C(nodes[c.target.node].uuid+'.'+({translation:'position',rotation:'quaternion',scale:'scale'})[prop],acc(s.input),acc(s.output))
 })
 return new T.AnimationClip(a.name,-1,tracks)
})
const mixer=new T.AnimationMixer(root)
export {fs,T,source,g,acc,root,meshes,nodes,actions,mixer}

const v3=new T.Vector3(),w3=new T.Vector3()
function update(){
 root.updateMatrixWorld(true)
 for(let m of meshes){
  if(!m.skin)continue
  for(let obj of m.skin)obj.M.multiplyMatrices(nodes[obj.j].matrixWorld,obj.B)
  const pos=m.geometry.attributes.position
  for(let i=0;i<pos.count;i++){
   v3.set(0,0,0)
   for(let l=i*4;l<i*4+4&&m.weight[l];l++)v3.addScaledVector(w3.fromArray(m.p0,i*3).applyMatrix4(m.skin[m.joints[l]].M),m.weight[l])
   pos.setXYZ(i,v3.x,v3.y,v3.z)
  }
  m.geometry.boundsTree.refit();m.geometry.computeBoundingBox()
 }
}
export {update}
