const fs = require('node:fs')
const validator = require('gltf-validator')
async function check() {
 for(const id of ['jelo_s1','jelo_s2','jelo_s3','popsicle','waffle_cone','pizza_eatable','corndog_eatable']){
  const b=fs.readFileSync('sculpt/actions/p91/native/exports/hyper_'+id+'.glb')
  const report=await validator.validateBytes(new Uint8Array(b),{maxIssues:10000})
  const {numErrors,numWarnings,messages}=report.issues
  console.log(id,numErrors,numWarnings,messages.filter(x=>x.severity<2).slice(0,2))
  if(numErrors||numWarnings)process.exitCode=1
 }
}
check()
