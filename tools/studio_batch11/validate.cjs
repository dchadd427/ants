const fs = require('node:fs')
const validator = require('gltf-validator')
const assert = require('node:assert/strict')
async function check() {
 for(const id of ['picnic','kitchen','winter','autumn']){
  const b=fs.readFileSync('sculpt/actions/p91/native/exports/hyper_biome_'+id+'.glb')
  const report=await validator.validateBytes(new Uint8Array(b),{maxIssues:10000})
  const {numErrors,numWarnings,messages}=report.issues
  const end=20+b.readUInt32LE(12)
  const g=JSON.parse(b.subarray(20,end))
  let min=Infinity, tris=0
  for(const n of g.nodes){
   assert(!n.matrix&&!n.rotation&&!n.scale&&!n.children)
   for(const p of g.meshes[n.mesh].primitives){
    tris+=g.accessors[p.indices].count/3
    const a=g.accessors[p.attributes.POSITION],v=g.bufferViews[a.bufferView]
    assert.equal(a.componentType,5126)
    for(let i=0;i<a.count;i++){
     const y=b.readFloatLE(end+8+(v.byteOffset||0)+(a.byteOffset||0)+i*(v.byteStride||12)+4)
     min=Math.min(min,y+(n.translation?.[1]||0))
    }
   }
  }
  console.log(id,numErrors,numWarnings,min,tris,b.length,messages.filter(x=>x.severity<2).slice(0,2))
  if(numErrors||numWarnings||min!==0)process.exitCode=1
 }
}
check()
