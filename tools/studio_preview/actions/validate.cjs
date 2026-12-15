const v=require('gltf-validator'),fs=require('node:fs')
;(async()=>{
for(let fname of fs.readdirSync('actions/out').filter(s=>s.endsWith('.glb'))){
 const test=await v.validateBytes(new Uint8Array(fs.readFileSync('actions/out/'+fname)),{maxIssues:100,uri:fname})
 let x=test.issues,err=x.messages.filter(m=>m.severity<2)
 console.log(fname,test.info.totalTriangleCount,x.numErrors,x.numWarnings,[...new Set(err.map(m=>m.code))])
 if(err.length){console.log(JSON.stringify(err[0]).slice(0,180));process.exitCode=1}
}})()
