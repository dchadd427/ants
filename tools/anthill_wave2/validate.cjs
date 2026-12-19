const fs=require('node:fs'), v=require('gltf-validator');
(async()=>{for (const name of fs.readdirSync(process.argv[2]).filter(n=>/^hyper_hill_.*glb$/.test(n))){
const r=await v.validateBytes(new Uint8Array(fs.readFileSync(process.argv[2]+'/'+name)),{uri:name});
const {numErrors,numWarnings,messages}=r.issues;
console.log(name,numErrors,numWarnings,messages.filter(m=>m.severity<2).slice(0,3));
if(numErrors||numWarnings)process.exitCode=1;
}})()
