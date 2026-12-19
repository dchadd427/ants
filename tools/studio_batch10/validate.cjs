const fs = require("node:fs")
const validator = require("gltf-validator")
async function check() {
 for(const id of ["stump","concrete","metal","sand"]){
  const b=fs.readFileSync("sculpt/actions/p91/native/exports/hyper_biome_"+id+".glb")
  const report=await validator.validateBytes(new Uint8Array(b),{maxIssues:10000})
  const {numErrors,numWarnings,messages}=report.issues
  const n=b.readUInt32LE(12)
  const doc=JSON.parse(b.subarray(20,20+n))
  let low=Infinity, count=0
  for(const mesh of doc.meshes)for(const p of mesh.primitives){
   const a=doc.accessors[p.attributes.POSITION]
   const buf=doc.bufferViews[a.bufferView]
   for(let i=0;i<a.count;i++)low=Math.min(low,b.readFloatLE(n+28+buf.byteOffset+12*i+4))
   count+=doc.accessors[p.indices].count/3
  }
  console.log(id,numErrors,numWarnings,low.toFixed(4),count,messages.filter(x=>x.severity<2).slice(0,1))
  if(numErrors||numWarnings||low!==0) process.exitCode=1
 }
}
check()
