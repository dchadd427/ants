const fs = require("node:fs")
const assert = require("node:assert/strict")
const THREE = require("three")
global.self = global
// Headless geometry check. The proof renderer decodes the embedded images.
global.createImageBitmap = async () => ({width:2048,height:2048,close(){}})
async function run(){
 const {GLTFLoader}=await import(require("node:url").pathToFileURL(require.resolve("three/addons/loaders/GLTFLoader.js")))
 for (const name of ["stump","concrete","metal","sand"]){
  const b=fs.readFileSync("sculpt/actions/p91/native/exports/hyper_biome_"+name+".glb")
  const {scene}=await new GLTFLoader().parseAsync(Uint8Array.from(b).buffer,"")
  scene.updateMatrixWorld(true)
  const box=new THREE.Box3().setFromObject(scene,true)
  const center=box.getCenter(new THREE.Vector3())
  assert.equal(box.min.y,0)
  const size=box.getSize(new THREE.Vector3())
  assert(Math.abs(size.x-2)<.16 && Math.abs(size.z-2)<.16)
  for(let i=0;i<24;i++){
   const eye=new THREE.Vector3(3*Math.cos(i*Math.PI/12),i%2?2:.24,3*Math.sin(i*Math.PI/12))
   const ray=new THREE.Raycaster(eye,center.clone().sub(eye).normalize())
   assert(ray.intersectObject(scene,true).length)
  }
  console.log(name,size.toArray(),24)
 }
}
run()
