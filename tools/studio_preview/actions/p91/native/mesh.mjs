import {syncFootfalls} from './gait.mjs'
import fs from 'node:fs'
import assert from 'node:assert/strict'
import {MeshoptSimplifier as opt} from 'meshoptimizer'
import {open} from '../../glb.mjs'
await opt.ready
fs.mkdirSync('exports',{recursive:true})
const roles=['worker','fire','swimmer','thief','combat','bomber']
for(const role of roles.filter(k=>!process.env.ONLY||process.env.ONLY===k))for(const lod of [0,1]){
 const rig=open('../../out/'+role+'.glb')
 const g=rig.doc,out=[],used=new Map(),mats=[],classes=new Map(),orig=g.materials
 const b=[],a=[];let offset=0,faces=0,verts=0
 const types={5121:Uint8Array,5123:Uint16Array,5125:Uint32Array,5126:Float32Array}
 function append(data,def){
  const raw=Buffer.from(data.buffer,data.byteOffset,data.byteLength),pad=(4-raw.length%4)%4
  const i=b.push({buffer:0,byteOffset:offset,byteLength:raw.length})-1
  offset+=raw.length+pad
  out.push(raw,Buffer.alloc(pad))
  return a.push({...def,bufferView:i,byteOffset:0})-1
 }
 const copy=id=>{
  if(!used.has(id))used.set(id,append(rig.read(id),g.accessors[id]))
  return used.get(id)
 }
 const clouds=new Set(g.nodes.filter(n=>/^(smoke|dust) roll /.test(n.name)).flatMap(n=>g.meshes[n.mesh].primitives.map(p=>p.material)))
 assert(clouds.size===2)
 function matID(id){
  const m=orig[id],base=m.pbrMetallicRoughness
  const team=/Jade chitin|Polished jade claws|Combat - orbit|Ocean green/i.test(m.name)
  const shiny=base.metallicFactor>.4
  const transparent=m.alphaMode==='BLEND',glow=m.emissiveFactor?.some(x=>x>.07)
  const nm=clouds.has(id)?'drifting_cloud':team?'chitin_team':transparent?'glass_clear':glow?'sparkle':shiny?'gear_gold_metal':base.roughnessFactor<.27?'eye_shine':base.roughnessFactor>.59?'cloth_felt':'lacquer'
  const key=nm+(glow?Math.round(m.emissiveFactor[1]*5):'')+(transparent?Math.round(5*base.baseColorFactor[3]):'')
  if(!classes.has(key)){
   const mm={name:nm,doubleSided:true,pbrMetallicRoughness:{baseColorFactor:[1,1,1,transparent?base.baseColorFactor[3]:1],metallicFactor:shiny?.67:.018,roughnessFactor:team?.33:Math.max(.16,base.roughnessFactor??.4)}}
   if(transparent)mm.alphaMode='BLEND'
   if(glow)mm.emissiveFactor=m.emissiveFactor
   classes.set(key,mats.push(mm)-1)
  }
  return [classes.get(key),team?[1,1,1,1]:base.baseColorFactor]
 }
 let slotCount=0
 const blends=new Set(),sel=new Map()
 function convert(p,skin,fx,name){
  const src=p.attributes,vs=rig.read(src.POSITION),n=vs.length/3
  const v=key=>src[key]===undefined?null:rig.read(src[key])
  const color=v('COLOR_0'),norm=v('NORMAL'),j=v('JOINTS_0'),w=v('WEIGHTS_0')
  const [material,factor]=matID(p.material)
  const ii=p.indices===undefined?Uint32Array.from({length:n},(_,i)=>i):new Uint32Array(rig.read(p.indices))
  const min=lod?24:60,keep=(lod?.096:.24)*(fx?.68:1)
  let ix=ii
  const particles=/^Powder /.test(name)
  const billow=/^(smoke roll|fire roll|dust roll)/.test(name)
  const fraction=billow?(lod?.095:.222):keep
  // Keep every tiny island from disappearing in the general simplifier.
  // Each fleck becomes a tetrahedron, retaining its own baked colors and trajectory.
  if(particles){
   const compact=[]
   for(let j=0,base=0;j<33;j++){
    const [sides,rings]=j<5?[6,4]:[4,2]
    const last=base+1+sides*(rings-1)
    const b=base+1+Math.floor((rings-1)/2)*sides
    const d=b+Math.floor(sides/3),e=b+Math.round(2*sides/3)
    if(!lod&&j<4)compact.push(base,b,d,base,d,e,base,e,b,last,d,b,last,e,d,last,b,e)
    else if(!lod||j<20)compact.push(base,b,d,base,d,e,base,e,b,b,e,d)
    base=last+1
    if(j===32)assert.equal(base,n)
   }
   ix=Uint32Array.from(compact)
  }
  if(!particles&&ii.length>min*3&&name!=='Bandana stroke'){
   const reduced=opt.simplify(ii,vs,3,3*Math.max(min,Math.floor(ii.length*fraction/3)),lod?.058:.015,['Permissive','RegularizeLight'])[0]
   if(reduced.length>=12)ix=reduced
  }
  const [remap,total]=opt.compactMesh(ix)
  const pts=new Float32Array(total*3),ns=new Float32Array(total*3),cs=new Uint8Array(total*4)
  const ws=w?new Float32Array(total*4):null,js=j?new Uint16Array(total*4):null
  const low=[Infinity,Infinity,Infinity],high=low.map(x=>-x)
  const csSize=color?color.length/n:0,cmul=color instanceof Float32Array?255:1
  for(let l=0;l<n;l++){
   const idx=remap[l];if(idx>=total)continue
   for(let h=0;h<3;h++){
    const x=vs[l*3+h]
    low[h]=Math.min(low[h],x);high[h]=Math.max(high[h],x)
    pts[idx*3+h]=x;ns[idx*3+h]=norm[l*3+h]
    const c=color?color[csSize*l+h]*cmul:255
    cs[idx*4+h]=Math.min(255,Math.round(factor[h]*c))
   }
   cs[idx*4+3]=255
   if(w){
    const blend=[]
    for(let h=0;h<4;h++){
     js[4*idx+h]=j[l*4+h];ws[4*idx+h]=w[l*4+h]
     if(Math.round(w[l*4+h]*6))blend.push([j[l*4+h],Math.round(w[l*4+h]*6)])
    }
    blends.add(skin+'-'+blend.sort().join())
   }
  }
  verts+=total;faces+=ix.length/3
  const def=(type='VEC3',componentType=5126)=>({type,componentType,count:total})
  const attributes={POSITION:append(pts,{...def(),min:low,max:high}),NORMAL:append(ns,def()),COLOR_0:append(cs,{...def('VEC4',5121),normalized:true})}
  if(w){attributes.WEIGHTS_0=append(ws,def('VEC4'));attributes.JOINTS_0=append(js,def('VEC4',5123))}
  const indexBuffer=ids=>append(new Uint16Array(ids),{count:ids.length,type:'SCALAR',componentType:5123})
  // Leg paint has a green thigh and a dark red tarsus on a single surface.
  // Give the colored shell the game's team material while retaining the feet.
  if(orig[p.material].name==='Chestnut segments'){
   const chitin=matID(orig.findIndex(o=>o.name==='Jade chitin'))[0]
   const ao=cs.slice(), shell=[],boots=[]
   for(let u=0;u<cs.length;u+=4)ao[u]=ao[u+1]=ao[u+2]=Math.min(255,Math.round(cs[u+1]/.185))
   for(let i=0;i<ix.length;i+=3){
    const face=[ix[i],ix[i+1],ix[i+2]]
    const green=face.filter(x=>cs[x*4+1]>cs[x*4]).length
    ;(green>=2?shell:boots).push(...face)
   }
   const result=[]
   if(shell.length)result.push({material:chitin,indices:indexBuffer(shell),attributes:{...attributes,COLOR_0:append(ao,{...def('VEC4',5121),normalized:true})}})
   if(boots.length)result.push({material,indices:indexBuffer(boots),attributes})
   return result
  }
  const indices=indexBuffer(ix)
  return {indices,attributes,material}
 }
 const adjusted=syncFootfalls(rig,role,append)
 const meshes=[]
 const skip=/^(Carried charge|Water surface|Ripples |Entrance shadow|Entrance rim|Droplet |Clod )/
 for(let [i,o]of g.nodes.entries()){
  if(o.mesh==null)continue
  if(skip.test(o.name)){delete o.mesh;continue}
  if(o.skin==null)slotCount++
  const m=g.meshes[o.mesh]
  o.mesh=meshes.push({name:o.name,primitives:m.primitives.flatMap(p=>convert(p,o.skin,!!o.extras?.effect,o.name))})-1
 }
 for(const s of g.skins)if(s.inverseBindMatrices!==undefined)s.inverseBindMatrices=copy(s.inverseBindMatrices)
 for(const c of g.animations)for(const s of c.samplers){if(adjusted.has(s))continue;s.input=copy(s.input);s.output=copy(s.output)}
 delete g.textures;delete g.images;delete g.samplers;delete g.extensionsUsed;delete g.extensionsRequired
 Object.assign(g,{meshes,materials:mats,buffers:[{byteLength:offset}],accessors:a,bufferViews:b})
 const json=Buffer.from(JSON.stringify(g)),padded=Buffer.concat([json,Buffer.alloc((4-json.length%4)%4,32)])
 const header=new Uint32Array([0x46546c67,2,28+padded.length+offset,padded.length,0x4e4f534a])
 const glb=Buffer.concat([Buffer.from(header.buffer),padded,Buffer.from(new Uint32Array([offset,0x004e4942]).buffer),...out])
 console.log(role,lod,verts,faces,glb.length,slotCount+blends.size,mats.length)
 assert(slotCount+blends.size<=255&&g.nodes.length<=255&&mats.length<=32)
 fs.writeFileSync('exports/ant_'+role+'_lod'+lod+'.glb',glb)
}
